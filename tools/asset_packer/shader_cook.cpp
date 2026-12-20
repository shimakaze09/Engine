// Implements the packer's bgfx shader cook: reads the
// shader manifest (sources, stages, output stems, variant define sets),
// invokes bgfx shaderc per variant and platform profile into memory, and
// only when every output has compiled writes them all beside their final
// paths and renames them into place, under one cook stamp: a compile error
// or an interruption leaves the previous set whole, never a mix of two
// generations. Inputs are digested (manifest, sources, varying
// table, shaderc's shared include headers) and the cook's own logic
// revision joins the settings hash, so should_repack skips
// byte-identical cooks while any input edit or cook-behavior change
// recooks.

#include "shader_cook.h"

#include "packer_shared.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "engine/core/atomic_file.h"
#include "engine/core/hash.h"
#include "engine/core/json.h"
#include "engine/core/process.h"

namespace {

/// How long one shaderc run may take before the cook kills it: five
/// minutes, far past the seconds a compile takes on the slowest CI lane.
constexpr std::uint32_t kShadercTimeoutMs = 300000U;

// Cook-logic revision, folded into the settings hash. The stamp's other
// inputs cover only what the cook reads, so a change to what the cook
// *does* with identical inputs — argument construction, output fixups,
// any future transform — would otherwise never reach a build tree that
// already holds a valid stamp: the rebuilt packer would see identical
// hashes and skip. Bump this whenever the cook's observable output for
// identical inputs changes; a compile-time constant cannot test its own
// future bumps, so the bump is a review obligation ([REVIEW]).
constexpr const char *kCookLogicRevision = "cook-logic-2";

/// One engine profile tag with its shaderc platform/profile arguments, and
/// whether the API behind it has a compute stage.
struct ShaderProfile final {
  const char *tag;
  const char *platform;
  const char *profile;
  bool compute;
};

constexpr ShaderProfile kKnownProfiles[] = {
    {"glsl", "linux", "440", true},
    // OpenGL ES 3.0, WebGL2's API, has no compute stage, so compute
    // entries cook no essl binary and the web device reports no compute.
    {"essl", "android", "300_es", false},
    {"spirv", "linux", "spirv", true},
    {"metal", "osx", "metal", true},
    // dx11 cooks only on a Windows host: shaderc's DXBC backend needs
    // d3dcompiler. The shadow-array unit map fits DXBC's
    // 16-sampler cap, so Windows builds cook it by default.
    {"dx11", "windows", "s_5_0", true},
    // DXIL for Direct3D 12, through DXC, which ships with shaderc on
    // Windows and Linux hosts (not macOS). Like DXBC it drops samplers
    // read only through texelFetch from its uniform table, so the runtime
    // links it with spirv sidecars.
    {"dxil", "windows", "s_6_0", true},
};

/// The pipeline stage a manifest entry cooks for.
enum class ShaderStage : std::uint8_t {
  Vertex,
  Fragment,
  Compute,
};

/// shaderc's --type letter for `stage`.
const char *shaderc_stage_letter(ShaderStage stage) {
  switch (stage) {
  case ShaderStage::Vertex:
    return "v";
  case ShaderStage::Compute:
    return "c";
  case ShaderStage::Fragment:
  default:
    return "f";
  }
}

/// One manifest entry: a .sc source, its stage, the runtime output stem,
/// its variant define sets, and whether it is a draw stage that reads
/// storage buffers (`"storage": true`), which only an API with a compute
/// stage has.
struct ShaderEntry final {
  std::string source{};
  ShaderStage stage = ShaderStage::Fragment;
  std::string output{};
  std::vector<std::vector<std::string>> variants{};
  bool storage = false;
};

/// Whether `profile` cooks `entry`: every profile cooks the draw stages,
/// and only those whose API has a compute stage cook compute stages and
/// draw stages that read storage buffers.
bool profile_cooks_entry(const ShaderProfile &profile,
                         const ShaderEntry &entry) {
  return ((entry.stage != ShaderStage::Compute) && !entry.storage) ||
         profile.compute;
}

/// Reads entry `i`'s optional "storage" flag into `shader`; false, with
/// the reason printed, when it is present and not a boolean, or set on a
/// compute stage, which reads storage whatever it says.
bool read_storage_flag(engine::core::JsonParser &parser,
                       const engine::core::JsonValue &entry, std::size_t i,
                       ShaderEntry *shader) {
  engine::core::JsonValue field{};
  if (!parser.get_object_field(entry, "storage", &field)) {
    return true;
  }
  if (!parser.as_bool(field, &shader->storage) ||
      (shader->stage == ShaderStage::Compute)) {
    std::fprintf(stderr,
                 "shader cook: entry %zu \"storage\" must be a boolean on a "
                 "vertex or fragment entry\n",
                 i);
    return false;
  }
  return true;
}

/// FNV-1a over a string, continuing from a running hash, then one 0xFF
/// separator byte so adjacent fields cannot alias: without it, hashing
/// ("ab", "c") and ("a", "bc") would fold to the same settings hash and a
/// manifest edit that only moved a boundary would not force a recook.
std::uint64_t fnv_append(std::uint64_t hash, const char *text) {
  for (const char *c = text; *c != '\0'; ++c) {
    hash = engine::core::fnv1a_64_append(hash, static_cast<std::uint8_t>(*c));
  }
  return engine::core::fnv1a_64_append(hash, 0xFFU);
}

/// Deterministic variant key: sorted defines joined with '-', or
/// "default" for the empty set. The runtime derives the same key from a
/// requested define set to locate the cooked binary.
std::string variant_key(std::vector<std::string> defines) {
  if (defines.empty()) {
    return "default";
  }
  std::sort(defines.begin(), defines.end());
  std::string key;
  for (std::size_t i = 0U; i < defines.size(); ++i) {
    if (i > 0U) {
      key += "-";
    }
    key += defines[i];
  }
  return key;
}

/// True for a manifest define the preprocessor can act on: an identifier,
/// optionally followed by '=' and a value of identifier, digit, sign or
/// decimal-point characters. A define outside that grammar cannot name a
/// macro, so it is a manifest error rather than something to forward.
bool is_valid_define(const std::string &define) {
  const auto is_identifier_start = [](char c) {
    return ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) ||
           (c == '_');
  };
  const auto is_identifier_char = [&](char c) {
    return is_identifier_start(c) || ((c >= '0') && (c <= '9'));
  };
  if (define.empty() || !is_identifier_start(define[0])) {
    return false;
  }
  std::size_t i = 1U;
  while ((i < define.size()) && is_identifier_char(define[i])) {
    ++i;
  }
  if (i == define.size()) {
    return true;
  }
  if (define[i] != '=') {
    return false;
  }
  for (++i; i < define.size(); ++i) {
    const char c = define[i];
    if (!is_identifier_char(c) && (c != '.') && (c != '+') && (c != '-')) {
      return false;
    }
  }
  return true;
}

/// True for a manifest source or output entry the cook may compose into
/// a path: exactly one plain filename component. Separator characters,
/// drive designators and the dot directories are refused, so an authored
/// entry cannot address anything outside the manifest's directory or the
/// cook's output root — every path the cook derives (source reads,
/// staged writes, committed binaries, stamp records) stays inside its
/// root by construction, with no canonicalization step to get wrong.
/// ':' also covers NTFS alternate data streams and Windows
/// drive-relative names, which have no separator to catch.
bool is_manifest_filename(const std::string &name) {
  if (name.empty() || (name == ".") || (name == "..")) {
    return false;
  }
  for (const char c : name) {
    if ((c == '/') || (c == '\\') || (c == ':')) {
      return false;
    }
  }
  return true;
}

/// Reads the manifest JSON into shader entries; false on parse or shape
/// errors (logged).
bool read_manifest(const char *manifestPath,
                   std::vector<ShaderEntry> *outEntries) {
  FILE *file = std::fopen(manifestPath, "rb");
  if (file == nullptr) {
    std::fprintf(stderr, "shader cook: cannot open manifest %s\n",
                 manifestPath);
    return false;
  }
  std::fseek(file, 0, SEEK_END);
  const long size = std::ftell(file);
  std::fseek(file, 0, SEEK_SET);
  std::string text(static_cast<std::size_t>(size > 0 ? size : 0), '\0');
  const std::size_t read =
      (size > 0) ? std::fread(text.data(), 1U, text.size(), file) : 0U;
  std::fclose(file);
  if (read != text.size()) {
    std::fprintf(stderr, "shader cook: failed reading manifest %s\n",
                 manifestPath);
    return false;
  }

  engine::core::JsonParser parser;
  if (!parser.parse(text.c_str(), text.size()) || (parser.root() == nullptr)) {
    std::fprintf(stderr, "shader cook: manifest %s is not valid JSON\n",
                 manifestPath);
    return false;
  }
  const engine::core::JsonValue *shaders =
      parser.get_object_field(*parser.root(), "shaders");
  if (shaders == nullptr) {
    std::fprintf(stderr, "shader cook: manifest missing \"shaders\" array\n");
    return false;
  }
  const std::size_t count = parser.array_size(*shaders);
  if (count == 0U) {
    std::fprintf(stderr, "shader cook: manifest lists no shaders\n");
    return false;
  }
  // The manifest is as long as the author makes it, so its entries are
  // walked by value rather than through the parser's bounded pointer
  // scratch, which a larger manifest exhausted into a silent refusal.
  for (std::size_t i = 0U; i < count; ++i) {
    engine::core::JsonValue entry{};
    if (!parser.get_array_element(*shaders, i, &entry)) {
      std::fprintf(stderr, "shader cook: entry %zu is unreadable\n", i);
      return false;
    }
    ShaderEntry shader{};
    char buffer[256] = {};
    engine::core::JsonValue field{};
    if (!parser.get_object_field(entry, "source", &field) ||
        !parser.copy_string(field, buffer, sizeof(buffer))) {
      std::fprintf(stderr, "shader cook: entry %zu missing source\n", i);
      return false;
    }
    shader.source = buffer;
    if (!is_manifest_filename(shader.source)) {
      std::fprintf(stderr,
                   "shader cook: entry %zu source \"%s\" must be a plain "
                   "filename\n",
                   i, shader.source.c_str());
      return false;
    }
    if (!parser.get_object_field(entry, "type", &field) ||
        !parser.copy_string(field, buffer, sizeof(buffer))) {
      std::fprintf(stderr, "shader cook: entry %zu missing type\n", i);
      return false;
    }
    if (std::strcmp(buffer, "vertex") == 0) {
      shader.stage = ShaderStage::Vertex;
    } else if (std::strcmp(buffer, "fragment") == 0) {
      shader.stage = ShaderStage::Fragment;
    } else if (std::strcmp(buffer, "compute") == 0) {
      shader.stage = ShaderStage::Compute;
    } else {
      std::fprintf(stderr, "shader cook: entry %zu type must be vertex, "
                           "fragment or compute\n",
                   i);
      return false;
    }
    if (!parser.get_object_field(entry, "output", &field) ||
        !parser.copy_string(field, buffer, sizeof(buffer))) {
      std::fprintf(stderr, "shader cook: entry %zu missing output\n", i);
      return false;
    }
    shader.output = buffer;
    if (!is_manifest_filename(shader.output)) {
      std::fprintf(stderr,
                   "shader cook: entry %zu output \"%s\" must be a plain "
                   "filename\n",
                   i, shader.output.c_str());
      return false;
    }
    engine::core::JsonValue variants{};
    if (!parser.get_object_field(entry, "variants", &variants)) {
      std::fprintf(stderr, "shader cook: entry %zu missing variants\n", i);
      return false;
    }
    const std::size_t variantCount = parser.array_size(variants);
    for (std::size_t v = 0U; v < variantCount; ++v) {
      engine::core::JsonValue variant{};
      if (!parser.get_array_element(variants, v, &variant)) {
        std::fprintf(stderr, "shader cook: entry %zu variant %zu unreadable\n",
                     i, v);
        return false;
      }
      std::vector<std::string> defines;
      const std::size_t defineCount = parser.array_size(variant);
      for (std::size_t d = 0U; d < defineCount; ++d) {
        engine::core::JsonValue define{};
        if (!parser.get_array_element(variant, d, &define) ||
            !parser.copy_string(define, buffer, sizeof(buffer))) {
          std::fprintf(stderr,
                       "shader cook: entry %zu variant %zu malformed\n", i,
                       v);
          return false;
        }
        if (!is_valid_define(buffer)) {
          std::fprintf(stderr,
                       "shader cook: entry %zu variant %zu define \"%s\" is "
                       "not a preprocessor macro\n",
                       i, v, buffer);
          return false;
        }
        defines.emplace_back(buffer);
      }
      shader.variants.push_back(std::move(defines));
    }
    if (shader.variants.empty()) {
      std::fprintf(stderr, "shader cook: entry %zu has no variants\n", i);
      return false;
    }
    if (!read_storage_flag(parser, entry, i, &shader)) {
      return false;
    }
    outEntries->push_back(std::move(shader));
  }
  return true;
}

/// Shrinks a GL-flavor fragment binary's MRT output declaration
/// (`out vec4 bgfx_FragData[N];`) to the highest index the shader
/// actually writes plus one. shaderc hardcodes N=8, which WebGL rejects
/// when it exceeds the context's MAX_DRAW_BUFFERS even though the
/// shader never writes the upper slots. Both counts are single digits,
/// so the rewrite is length-preserving and the container's code-length
/// field stays valid.
void shrink_frag_data_declaration(std::vector<char> &bytes) {
  const std::string_view text(bytes.data(), bytes.size());
  constexpr std::string_view kName = "bgfx_FragData[";
  std::size_t declDigit = std::string::npos;
  int declaredCount = -1;
  int maxUsed = -1;
  std::size_t pos = 0U;
  while ((pos = text.find(kName, pos)) != std::string_view::npos) {
    const std::size_t digitPos = pos + kName.size();
    pos = digitPos;
    if ((digitPos >= text.size()) || (text[digitPos] < '0') ||
        (text[digitPos] > '9') ||
        ((digitPos + 1U) >= text.size()) || (text[digitPos + 1U] != ']')) {
      continue; // multi-digit or malformed: leave the binary untouched
    }
    const int index = text[digitPos] - '0';
    // Declarations end the statement (`];`); everything else is a use.
    if (((digitPos + 2U) < text.size()) && (text[digitPos + 2U] == ';')) {
      declDigit = digitPos;
      declaredCount = index;
    } else if (index > maxUsed) {
      maxUsed = index;
    }
  }
  if ((declDigit == std::string::npos) || (maxUsed < 0) ||
      ((maxUsed + 1) >= declaredCount)) {
    return;
  }
  bytes[declDigit] = static_cast<char>('0' + (maxUsed + 1));
}

/// Rewrites every `texture2DArrayLodEXT` call in an essl binary to the
/// ES 3.00 built-in `textureLod`. glsl-optimizer lowers an explicit-LOD
/// array sample to that ES 2.0 extension name, and bgfx's GLES3 preamble
/// maps the 2D, 3D and cube LOD names but not this one, so the program
/// fails to compile at its first submit -- which bgfx treats as fatal.
/// The name is padded with spaces to its original length (whitespace
/// before the call's parenthesis is legal GLSL), so the container's
/// code-length field stays valid.
void rename_array_lod_samples(std::vector<char> &bytes) {
  constexpr std::string_view kExtension = "texture2DArrayLodEXT";
  constexpr std::string_view kBuiltin = "textureLod";
  static_assert(kBuiltin.size() < kExtension.size());
  const auto identifierChar = [](char c) {
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) ||
           ((c >= '0') && (c <= '9')) || (c == '_');
  };
  const std::string_view text(bytes.data(), bytes.size());
  std::size_t pos = 0U;
  while ((pos = text.find(kExtension, pos)) != std::string_view::npos) {
    const std::size_t end = pos + kExtension.size();
    const bool whole = ((pos == 0U) || !identifierChar(text[pos - 1U])) &&
                       ((end == text.size()) || !identifierChar(text[end]));
    if (whole) {
      std::memcpy(bytes.data() + pos, kBuiltin.data(), kBuiltin.size());
      std::memset(bytes.data() + pos + kBuiltin.size(), ' ',
                  kExtension.size() - kBuiltin.size());
    }
    pos = end;
  }
}

/// POSIX hosts drop shaderc's standard error: it reports per-invocation
/// progress there, and the cook prints its own failure line naming the
/// source and profile. Windows hosts inherit it.
#ifdef _WIN32
constexpr bool kDiscardShadercDiagnostics = false;
#else
constexpr bool kDiscardShadercDiagnostics = true;
#endif

/// Appends every ".sh" include beside the manifest to `paths`, sorted so
/// the digest order does not depend on the directory's. False when the
/// directory cannot be listed.
bool append_engine_includes(const std::filesystem::path &manifestDir,
                            std::vector<std::string> *paths) {
  std::error_code ec{};
  std::vector<std::string> includes;
  for (std::filesystem::directory_iterator it(manifestDir, ec), end;
       !ec && (it != end); it.increment(ec)) {
    if (it->path().extension() == ".sh") {
      includes.push_back(it->path().string());
    }
  }
  if (ec) {
    return false;
  }
  std::sort(includes.begin(), includes.end());
  paths->insert(paths->end(), includes.begin(), includes.end());
  return true;
}

/// One shaderc invocation: the source and its stage, the variant's
/// defines and profile, the include directories searched in order, and
/// where the binary goes.
struct ShadercInvocation final {
  std::string shaderc{};
  std::string source{};
  std::string varying{};
  std::vector<std::string> includeDirs{};
  ShaderStage stage = ShaderStage::Fragment;
  std::vector<std::string> defines{};
  const ShaderProfile *profile = nullptr;
  std::string finalPath{};
  /// Whether shaderc's own standard error reaches the cook's: an authored
  /// source's compile error is the author's to read.
  bool showDiagnostics = !kDiscardShadercDiagnostics;
};

/// Builds the argument vector for `job`, staging its binary at
/// `stagedPath`. Each element is one argument the child receives
/// verbatim, so a value carrying spaces or a host shell's metacharacters
/// stays a single argument.
std::vector<std::string>
build_shaderc_arguments(const ShadercInvocation &job,
                        const std::string &stagedPath) {
  std::vector<std::string> arguments{
      "-f",           job.source,
      "-o",           stagedPath,
      "--type",       shaderc_stage_letter(job.stage),
      "--platform",   job.profile->platform,
      "-p",           job.profile->profile,
      "--varyingdef", job.varying};
  // shaderc reads every -i in order (unlike --define).
  for (const std::string &includeDir : job.includeDirs) {
    arguments.emplace_back("-i");
    arguments.push_back(includeDir);
  }
  // shaderc reads --define once (bx's findOption returns the first
  // occurrence only) and splits that single value on ';', so a variant's
  // defines must ride one option value; repeating the option would
  // silently drop every define after the first. The manifest define
  // grammar excludes ';', so the join introduces no ambiguity.
  if (!job.defines.empty()) {
    std::string joined;
    for (std::size_t i = 0U; i < job.defines.size(); ++i) {
      if (i > 0U) {
        joined += ";";
      }
      joined += job.defines[i];
    }
    arguments.emplace_back("--define");
    arguments.push_back(std::move(joined));
  }
  return arguments;
}

/// Invokes shaderc for `job` into a staged sibling and returns the
/// finished binary in `outBytes`; false on any failure with the stage
/// cleaned up. Nothing at the final path is touched: the cook commits
/// every output together once all of them have compiled.
bool cook_one(const ShadercInvocation &job, std::vector<char> *outBytes) {
  const std::string &sourcePath = job.source;
  const ShaderProfile &profile = *job.profile;
  const ShaderStage stage = job.stage;
  const std::string stagedPath = job.finalPath + ".cooking";
  const std::vector<std::string> arguments =
      build_shaderc_arguments(job, stagedPath);
  std::vector<const char *> argv{job.shaderc.c_str()};
  for (const std::string &argument : arguments) {
    argv.push_back(argument.c_str());
  }
  argv.push_back(nullptr);
  engine::core::ProcessSpec spec{};
  spec.argv = argv.data();
  spec.standardError = job.showDiagnostics ? engine::core::ProcessStream::Inherit
                                           : engine::core::ProcessStream::Discard;
  // One compile takes seconds; a compiler still running after the limit
  // has hung, and the cook fails rather than waiting on it for ever.
  engine::core::ProcessRunLimits limits{};
  limits.timeoutMs = kShadercTimeoutMs;
  engine::core::ChildProcess child{};
  const std::expected<int, engine::core::ProcessError> run =
      engine::core::run_process(spec, child, limits);
  if (!run.has_value()) {
    std::fprintf(stderr, "shader cook: %s %s\n",
                 (run.error() == engine::core::ProcessError::TimedOut)
                     ? "killed after the time limit:"
                     : "cannot launch",
                 job.shaderc.c_str());
  }
  bool ok = run.has_value() && (*run == 0);
  std::vector<char> bytes;
  if (ok) {
    FILE *staged = std::fopen(stagedPath.c_str(), "rb");
    ok = (staged != nullptr);
    if (ok) {
      std::fseek(staged, 0, SEEK_END);
      const long size = std::ftell(staged);
      std::fseek(staged, 0, SEEK_SET);
      ok = (size > 0);
      if (ok) {
        bytes.resize(static_cast<std::size_t>(size));
        ok = (std::fread(bytes.data(), 1U, bytes.size(), staged) ==
              bytes.size());
      }
      std::fclose(staged);
    }
  }
  std::error_code ignored;
  std::filesystem::remove(stagedPath, ignored);
  if (!ok) {
    std::fprintf(stderr, "shader cook: shaderc failed for %s (%s)\n",
                 sourcePath.c_str(), profile.tag);
    return false;
  }
  // GL-flavor binaries embed source; spirv/metal are untouched bytecode.
  const bool glFlavor = (std::strcmp(profile.tag, "glsl") == 0) ||
                        (std::strcmp(profile.tag, "essl") == 0);
  if ((stage == ShaderStage::Fragment) && glFlavor) {
    shrink_frag_data_declaration(bytes);
  }
  if (std::strcmp(profile.tag, "essl") == 0) {
    rename_array_lod_samples(bytes);
  }
  if (glFlavor) {
    // glsl-optimizer reduces an empty main body (depth-only fragment
    // stages) to a bodyless prototype, which GL rejects; restore the
    // definition with a same-length rewrite so the container's
    // code-length field stays valid.
    constexpr std::string_view kPrototype = "void main ();";
    constexpr std::string_view kDefinition = "void main(){}";
    static_assert(kPrototype.size() == kDefinition.size());
    const std::string_view text(bytes.data(), bytes.size());
    const std::size_t at = text.find(kPrototype);
    if (at != std::string_view::npos) {
      std::memcpy(bytes.data() + at, kDefinition.data(), kDefinition.size());
    }
  }
  *outBytes = std::move(bytes);
  return true;
}

/// The sibling each output is written to before any output replaces its
/// predecessor.
std::string next_path(const std::string &finalPath) {
  return finalPath + ".next";
}

/// Commits a fully compiled output set. Every binary is first written,
/// durably, beside its final path; only when all of them are on disk is
/// each renamed over its predecessor. A write failure removes what was
/// staged and leaves the previous set, and the stamp certifying it,
/// untouched. The renames that follow are single-file atomic operations
/// on files already written; a failure among them is reported and the
/// stamp is not rewritten, so the set is never certified.
bool commit_outputs(const std::vector<std::string> &outputs,
                    const std::vector<std::vector<char>> &binaries) {
  std::error_code ignored;
  for (std::size_t i = 0U; i < outputs.size(); ++i) {
    const std::string staged = next_path(outputs[i]);
    if (!engine::core::atomic_write_file(staged.c_str(), binaries[i].data(),
                                         binaries[i].size())) {
      std::fprintf(stderr, "shader cook: cannot stage %s\n",
                   outputs[i].c_str());
      for (std::size_t j = 0U; j <= i; ++j) {
        std::filesystem::remove(next_path(outputs[j]), ignored);
      }
      return false;
    }
  }
  for (const std::string &output : outputs) {
    std::error_code error;
    std::filesystem::rename(next_path(output), output, error);
    if (error) {
      std::fprintf(stderr, "shader cook: cannot commit %s\n", output.c_str());
      return false;
    }
  }
  return true;
}

/// The profiles a comma-separated list names, in its order; false, with
/// the unknown tag or the empty list named on stderr, otherwise.
bool parse_profiles(const std::string &csv,
                    std::vector<ShaderProfile> *outProfiles) {
  std::size_t start = 0U;
  while (start <= csv.size()) {
    std::size_t end = csv.find(',', start);
    if (end == std::string::npos) {
      end = csv.size();
    }
    const std::string tag = csv.substr(start, end - start);
    start = end + 1U;
    if (tag.empty()) {
      continue;
    }
    bool known = false;
    for (const ShaderProfile &profile : kKnownProfiles) {
      if (tag == profile.tag) {
        outProfiles->push_back(profile);
        known = true;
        break;
      }
    }
    if (!known) {
      std::fprintf(stderr, "shader cook: unknown profile %s\n", tag.c_str());
      return false;
    }
  }
  if (outProfiles->empty()) {
    std::fprintf(stderr, "shader cook: no profiles requested\n");
    return false;
  }
  return true;
}

} // namespace

int run_shader_cook(int argc, char **argv) {
  const char *manifestPath = nullptr;
  const char *outDir = nullptr;
  const char *shadercPath = nullptr;
  const char *includeDir = nullptr;
  std::string profilesCsv = engine::tools::kHostShaderProfiles;
  const char *platformTag = kCookPlatformTag;
  bool force = false;

  for (int i = 1; i < argc; ++i) {
    const auto takes_value = [&](const char *flag,
                                 const char **out) -> bool {
      if (std::strcmp(argv[i], flag) == 0) {
        if ((i + 1) >= argc) {
          std::fprintf(stderr, "shader cook: %s needs a value\n", flag);
          return false;
        }
        ++i;
        *out = argv[i];
        return true;
      }
      return false;
    };
    const char *value = nullptr;
    if (takes_value("--shader-manifest", &manifestPath) ||
        takes_value("--shader-out", &outDir) ||
        takes_value("--shaderc", &shadercPath) ||
        takes_value("--shader-include", &includeDir) ||
        takes_value("--platform", &platformTag)) {
      continue;
    }
    if (takes_value("--profiles", &value)) {
      profilesCsv = value;
      continue;
    }
    if (std::strcmp(argv[i], "--force") == 0) {
      force = true;
      continue;
    }
    std::fprintf(stderr, "shader cook: unknown argument %s\n", argv[i]);
    return 1;
  }
  if ((manifestPath == nullptr) || (outDir == nullptr) ||
      (shadercPath == nullptr) || (includeDir == nullptr)) {
    std::fprintf(stderr,
                 "usage: asset_packer --shader-manifest <shaders.manifest> "
                 "--shader-out <dir> --shaderc <path> --shader-include "
                 "<bgfx src dir> [--profiles glsl,essl,spirv] [--force] "
                 "[--platform <tag>]\n");
    return 1;
  }
  if (!is_valid_platform_tag(platformTag)) {
    std::fprintf(stderr, "shader cook: invalid platform tag\n");
    return 1;
  }

  // The stamp records output paths verbatim, so a relative
  // --shader-out must never build path strings that mismatch a prior
  // absolute run's records — the stale sweep would then delete the
  // whole just-cooked set before the stamp hashes it. Anchor the out
  // dir once; every output, index, and stamp path derives from it.
  std::error_code outDirError{};
  const std::string outDirAbsolute =
      std::filesystem::absolute(std::filesystem::path(outDir), outDirError)
          .lexically_normal()
          .string();
  if (outDirError) {
    std::fprintf(stderr, "shader cook: cannot resolve --shader-out %s\n",
                 outDir);
    return 1;
  }
  outDir = outDirAbsolute.c_str();

  std::vector<ShaderProfile> profiles;
  if (!parse_profiles(profilesCsv, &profiles)) {
    return 1;
  }

  std::vector<ShaderEntry> entries;
  if (!read_manifest(manifestPath, &entries)) {
    return 1;
  }

  const std::filesystem::path manifestDir =
      std::filesystem::path(manifestPath).parent_path();
  const std::string varyingPath =
      (manifestDir / "varying.def.sc").string();

  // Inputs: manifest + every source + varying table + shaderc's shared
  // include headers + the engine's own includes beside the manifest (the
  // surface fragments a pass wraps). Any content change recooks the whole
  // set.
  std::vector<std::string> dependencyPaths = {
      manifestPath, varyingPath,
      (std::filesystem::path(includeDir) / "bgfx_shader.sh").string(),
      (std::filesystem::path(includeDir) / "bgfx_compute.sh").string()};
  for (const ShaderEntry &entry : entries) {
    dependencyPaths.push_back((manifestDir / entry.source).string());
  }
  if (!append_engine_includes(manifestDir, &dependencyPaths)) {
    std::fprintf(stderr, "shader cook: cannot list the includes beside %s\n",
                 manifestPath);
    return 1;
  }
  std::vector<DependencyDigest> digests;
  if (!build_dependency_digests(dependencyPaths, &digests)) {
    std::fprintf(stderr, "shader cook: missing input file\n");
    return 1;
  }
  sort_dependency_digests(digests);

  bool sourceOk = false;
  const std::uint64_t sourceHash = hash_file_contents(manifestPath, &sourceOk);
  if (!sourceOk) {
    return 1;
  }
  // Settings analog: the cook-logic revision, the requested profile set,
  // and every variant define participate in the cook key, so a logic,
  // profile, or variant change recooks.
  std::uint64_t settingsHash = engine::core::kFnv1a64Offset;
  settingsHash = fnv_append(settingsHash, kCookLogicRevision);
  settingsHash = fnv_append(settingsHash, profilesCsv.c_str());
  for (const ShaderEntry &entry : entries) {
    settingsHash = fnv_append(settingsHash, entry.output.c_str());
    for (const std::vector<std::string> &variant : entry.variants) {
      settingsHash =
          fnv_append(settingsHash, variant_key(variant).c_str());
    }
  }

  const std::string stampBase =
      (std::filesystem::path(outDir) / "bgfx_shaders").string();
  std::vector<std::string> outputs;
  for (const ShaderEntry &entry : entries) {
    for (const std::vector<std::string> &variant : entry.variants) {
      for (const ShaderProfile &profile : profiles) {
        if (!profile_cooks_entry(profile, entry)) {
          continue;
        }
        outputs.push_back((std::filesystem::path(outDir) /
                           (entry.output + "." + variant_key(variant) +
                            "." + profile.tag + ".bin"))
                              .string());
      }
    }
  }

  if (!force && !should_repack(stampBase.c_str(), sourceHash, digests,
                               settingsHash, platformTag)) {
    std::printf("shader cook: up to date (%zu outputs)\n", outputs.size());
    return 0;
  }

  if (!ensure_directory_exists(outDir)) {
    std::fprintf(stderr, "shader cook: cannot create %s\n", outDir);
    return 1;
  }

  // Every output compiles into memory before any is written: a compile
  // error in the last shader must not leave the first one's new binary
  // beside the old ones, a mix that links with mismatched varyings.
  std::vector<std::vector<char>> binaries;
  binaries.reserve(outputs.size());
  std::size_t outputIndex = 0U;
  for (const ShaderEntry &entry : entries) {
    for (const std::vector<std::string> &variant : entry.variants) {
      for (const ShaderProfile &profile : profiles) {
        if (!profile_cooks_entry(profile, entry)) {
          continue;
        }
        const std::string &finalPath = outputs[outputIndex];
        ++outputIndex;
        ShadercInvocation job{};
        job.shaderc = shadercPath;
        job.source = (manifestDir / entry.source).string();
        job.varying = varyingPath;
        job.includeDirs = {includeDir};
        job.stage = entry.stage;
        job.defines = variant;
        job.profile = &profile;
        job.finalPath = finalPath;
        std::vector<char> bytes;
        if (!cook_one(job, &bytes)) {
          // Nothing was written: the previous set and the stamp that
          // certifies it are exactly as they were.
          return 1;
        }
        binaries.push_back(std::move(bytes));
      }
    }
  }
  if (!commit_outputs(outputs, binaries)) {
    return 1;
  }

  // The stamp anchors on its output file, so the cook's primary output
  // is a deterministic index of the committed binaries at the stamp
  // base path.
  std::string index = "# bgfx shader cook index (profiles: " + profilesCsv +
                      ")\n";
  for (const std::string &output : outputs) {
    index += std::filesystem::path(output).filename().string() + "\n";
  }
  if (!engine::core::atomic_write_file(stampBase.c_str(), index.data(),
                                       index.size())) {
    std::fprintf(stderr, "shader cook: index write failed\n");
    return 1;
  }

  if (!remove_stale_outputs(stampBase.c_str(), outputs)) {
    return 1;
  }
  // No producing source asset: shader variants are cooked from a
  // manifest, not from an asset that carries an identity, so the stamp
  // records no provenance for them.
  if (!write_cook_stamp(stampBase.c_str(), nullptr, sourceHash, digests,
                        settingsHash, platformTag, outputs)) {
    std::fprintf(stderr, "shader cook: stamp write failed\n");
    return 1;
  }
  std::printf("shader cook: %zu outputs committed\n", outputs.size());
  return 0;
}

namespace engine::tools {

std::uint64_t fold_shader_profiles(std::uint64_t settingsHash,
                                   const ShaderToolchain &toolchain) {
  return fnv_append(settingsHash, toolchain.profiles.c_str());
}

bool fragment_cook_inputs(const ShaderToolchain &toolchain,
                          const std::string &source,
                          std::vector<std::string> *outPaths) {
  const std::filesystem::path engineDir(toolchain.engineShaders);
  outPaths->push_back((engineDir / source).string());
  outPaths->push_back((engineDir / "varying.def.sc").string());
  outPaths->push_back(
      (std::filesystem::path(toolchain.bgfxInclude) / "bgfx_shader.sh")
          .string());
  return append_engine_includes(engineDir, outPaths);
}

bool cook_fragment_variants(const ShaderToolchain &toolchain,
                            const FragmentVariantCook &cook,
                            std::vector<std::string> *outOutputs) {
  std::vector<ShaderProfile> profiles;
  if (!parse_profiles(toolchain.profiles, &profiles)) {
    return false;
  }
  const std::filesystem::path engineDir(toolchain.engineShaders);
  ShadercInvocation job{};
  job.shaderc = toolchain.shaderc;
  job.source = (engineDir / cook.source).string();
  job.varying = (engineDir / "varying.def.sc").string();
  job.includeDirs = cook.includeDirs;
  job.includeDirs.push_back(engineDir.string());
  job.includeDirs.push_back(toolchain.bgfxInclude);
  job.stage = ShaderStage::Fragment;
  job.showDiagnostics = true;
  std::vector<std::string> outputs;
  std::vector<std::vector<char>> binaries;
  for (const std::vector<std::string> &variant : cook.variants) {
    // The key is the variant's own defines, the ones the runtime asks
    // for; the always-on defines select what the source wraps.
    job.defines = cook.alwaysDefined;
    job.defines.insert(job.defines.end(), variant.begin(), variant.end());
    for (const ShaderProfile &profile : profiles) {
      job.profile = &profile;
      job.finalPath = cook.outputBase + "." + variant_key(variant) + "." +
                      profile.tag + ".bin";
      std::vector<char> bytes;
      if (!cook_one(job, &bytes)) {
        return false;
      }
      outputs.push_back(job.finalPath);
      binaries.push_back(std::move(bytes));
    }
  }
  if (!ensure_directory_exists(std::filesystem::path(cook.outputBase)
                                   .parent_path()
                                   .string()
                                   .c_str()) ||
      !commit_outputs(outputs, binaries)) {
    return false;
  }
  outOutputs->insert(outOutputs->end(), outputs.begin(), outputs.end());
  return true;
}

} // namespace engine::tools

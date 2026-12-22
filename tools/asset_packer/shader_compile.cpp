// Implements the packer's shader compiles, declared in shader_compile.h:
// shaderc started for each with its arguments as they are, no shell
// between, several children polled at a time, and each binary read back and
// corrected once its child has exited.

#include "shader_compile.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#include "engine/core/process.h"

namespace engine::tools {

namespace {

/// How long one shaderc run may take before the cook ends it: five
/// minutes, far past the seconds a compile takes on the slowest CI lane.
constexpr std::chrono::minutes kCompileTimeout{5};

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
        (text[digitPos] > '9') || ((digitPos + 1U) >= text.size()) ||
        (text[digitPos + 1U] != ']')) {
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

/// Restores the definition of an empty main in a GL-flavor binary.
/// glsl-optimizer reduces an empty main body (depth-only fragment stages)
/// to a bodyless prototype, which GL rejects; the rewrite keeps its length,
/// so the container's code-length field stays valid.
void define_empty_main(std::vector<char> &bytes) {
  constexpr std::string_view kPrototype = "void main ();";
  constexpr std::string_view kDefinition = "void main(){}";
  static_assert(kPrototype.size() == kDefinition.size());
  const std::string_view text(bytes.data(), bytes.size());
  const std::size_t at = text.find(kPrototype);
  if (at != std::string_view::npos) {
    std::memcpy(bytes.data() + at, kDefinition.data(), kDefinition.size());
  }
}

/// Corrects `compile`'s binary for the GL drivers that read it. Only the
/// GL-flavor binaries embed source; the others are left as compiled.
void correct_binary(const ShaderCompile &compile, std::vector<char> &bytes) {
  const bool essl = std::strcmp(compile.profile->tag, "essl") == 0;
  if (!essl && (std::strcmp(compile.profile->tag, "glsl") != 0)) {
    return;
  }
  if (compile.stage == ShaderStage::Fragment) {
    shrink_frag_data_declaration(bytes);
  }
  if (essl) {
    rename_array_lod_samples(bytes);
  }
  define_empty_main(bytes);
}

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

/// The arguments of the run of shaderc for `compile`, which writes its
/// binary to `stagedPath`. Each element is one argument the child receives
/// verbatim, so a value carrying spaces or a host shell's metacharacters
/// stays a single argument.
std::vector<std::string> shaderc_arguments(const ShaderCompile &compile,
                                           const std::string &stagedPath) {
  std::vector<std::string> arguments{
      "-f",           compile.source,
      "-o",           stagedPath,
      "--type",       shaderc_stage_letter(compile.stage),
      "--platform",   compile.profile->platform,
      "-p",           compile.profile->profile,
      "--varyingdef", compile.varying};
  // shaderc reads every -i in order (unlike --define).
  for (const std::string &includeDir : compile.includeDirs) {
    arguments.emplace_back("-i");
    arguments.push_back(includeDir);
  }
  // shaderc reads --define once (bx's findOption returns the first
  // occurrence only) and splits that single value on ';', so a variant's
  // defines must ride one option value; repeating the option would
  // silently drop every define after the first. The manifest define
  // grammar excludes ';', so the join introduces no ambiguity.
  if (!compile.defines.empty()) {
    std::string joined;
    for (std::size_t i = 0U; i < compile.defines.size(); ++i) {
      if (i > 0U) {
        joined += ";";
      }
      joined += compile.defines[i];
    }
    arguments.emplace_back("--define");
    arguments.push_back(std::move(joined));
  }
  return arguments;
}

/// Reads the whole of the file at `path`; false when it is missing or
/// empty, which no compiled shader is.
bool read_binary(const std::string &path, std::vector<char> *outBytes) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) {
    return false;
  }
  std::fseek(file, 0, SEEK_END);
  const long size = std::ftell(file);
  std::fseek(file, 0, SEEK_SET);
  bool ok = (size > 0);
  if (ok) {
    outBytes->resize(static_cast<std::size_t>(size));
    ok = (std::fread(outBytes->data(), 1U, outBytes->size(), file) ==
          outBytes->size());
  }
  std::fclose(file);
  return ok;
}

/// What the compiler `child` ran said, in whole lines, and that its start
/// is gone when it said more than the capture holds.
std::string compiler_message(const core::ChildProcess &child) {
  std::string_view text(child.output(), child.output_size());
  std::string message;
  if (child.output_truncated()) {
    message = "(the start of the compiler's output is left out)\n";
    text.remove_prefix(text.find('\n') + 1U);
  }
  message += text;
  // The child ended its lines for its own console; this process's
  // standard error does that again.
  std::erase(message, '\r');
  if (!message.empty() && (message.back() != '\n')) {
    message += '\n';
  }
  return message;
}

/// How many of `count` compiles run at once (run_shader_compiles).
std::size_t concurrent_compiles(std::size_t count) {
  // 0 when the machine does not say.
  const std::size_t threads = std::thread::hardware_concurrency();
  return std::min<std::size_t>(count, (threads > 3U) ? (threads - 1U) : 2U);
}

/// One child process and the compile it runs.
struct CompileSlot final {
  static constexpr std::size_t kIdle = static_cast<std::size_t>(-1);

  core::ChildProcess child{};
  /// The compile's index, or kIdle.
  std::size_t compile = kIdle;
  std::chrono::steady_clock::time_point started{};
};

/// The run of a cook's compiles: which start next, and the earliest known
/// to have failed.
class CompileRun final {
public:
  CompileRun(const std::vector<ShaderCompile> &compiles,
             std::vector<std::vector<char>> &binaries)
      : compiles_(compiles), binaries_(binaries), failed_(compiles.size()) {}

  bool run() {
    std::vector<CompileSlot> slots(concurrent_compiles(compiles_.size()));
    while (advance(slots)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (failed_ == compiles_.size()) {
      return true;
    }
    const ShaderCompile &compile = compiles_[failed_];
    std::fprintf(stderr, "%sshader cook: shaderc failed for %s (%s)\n",
                 reason_.c_str(), compile.source.c_str(), compile.profile->tag);
    return false;
  }

private:
  static std::string staged_path(const ShaderCompile &compile) {
    return compile.finalPath + ".cooking";
  }

  /// Collects what has finished and starts what is next. False once
  /// nothing runs and nothing is left to start.
  bool advance(std::vector<CompileSlot> &slots) {
    bool running = false;
    for (CompileSlot &slot : slots) {
      if (slot.compile != CompileSlot::kIdle) {
        poll(slot);
      }
      if ((slot.compile == CompileSlot::kIdle) && (next_ < failed_)) {
        start(slot, next_++);
      }
      running = running || (slot.compile != CompileSlot::kIdle);
    }
    return running;
  }

  void start(CompileSlot &slot, std::size_t index) {
    const ShaderCompile &compile = compiles_[index];
    const std::vector<std::string> arguments =
        shaderc_arguments(compile, staged_path(compile));
    std::vector<const char *> argv{compile.shaderc.c_str()};
    for (const std::string &argument : arguments) {
      argv.push_back(argument.c_str());
    }
    argv.push_back(nullptr);
    core::ProcessSpec spec{};
    spec.argv = argv.data();
    // The compiler prints its errors on standard output, after the source
    // it was given, so the end is what says why it failed. What it prints
    // of a compile that succeeds is progress, and dropped.
    spec.standardOutput = core::ProcessStream::Capture;
    spec.standardError = core::ProcessStream::Capture;
    spec.capture = core::ProcessCapture::End;
    if (!slot.child.start(spec)) {
      fail(index, "shader cook: cannot launch " + compile.shaderc + "\n");
      return;
    }
    slot.compile = index;
    slot.started = std::chrono::steady_clock::now();
  }

  void poll(CompileSlot &slot) {
    const ShaderCompile &compile = compiles_[slot.compile];
    if (slot.child.poll() == core::ProcessState::Running) {
      const bool timedOut =
          (std::chrono::steady_clock::now() - slot.started) >= kCompileTimeout;
      // One after a failure can change nothing the cook reports or writes.
      if (!timedOut && (slot.compile < failed_)) {
        return;
      }
      slot.child.kill();
      if (timedOut) {
        fail(slot.compile, "shader cook: killed after the time limit: " +
                               compile.shaderc + "\n");
      }
    } else {
      collect(slot);
    }
    std::error_code ignored;
    std::filesystem::remove(staged_path(compile), ignored);
    slot.compile = CompileSlot::kIdle;
  }

  /// Takes the binary of the compile that has exited in `slot`.
  void collect(const CompileSlot &slot) {
    const ShaderCompile &compile = compiles_[slot.compile];
    std::vector<char> &binary = binaries_[slot.compile];
    if ((slot.child.exit_code() != 0) ||
        !read_binary(staged_path(compile), &binary)) {
      fail(slot.compile, compiler_message(slot.child));
      return;
    }
    correct_binary(compile, binary);
  }

  /// Records that the compile at `index` failed and why, unless an earlier
  /// one has.
  void fail(std::size_t index, std::string reason) {
    if (index < failed_) {
      failed_ = index;
      reason_ = std::move(reason);
    }
  }

  const std::vector<ShaderCompile> &compiles_;
  std::vector<std::vector<char>> &binaries_;
  std::size_t next_ = 0U;
  /// The earliest failure, or how many compiles there are: nothing after
  /// it starts.
  std::size_t failed_ = 0U;
  std::string reason_{};
};

} // namespace

bool run_shader_compiles(const std::vector<ShaderCompile> &compiles,
                         std::vector<std::vector<char>> *outBinaries) {
  outBinaries->assign(compiles.size(), std::vector<char>{});
  return CompileRun(compiles, *outBinaries).run();
}

} // namespace engine::tools

// Implements the authored surface importer: a .surface source holds a
// surface fragment written to the contract in the engine's surface.sh,
// and cooks into the forward pass (pbr.fs.sc) wrapped around it, as the
// engine's own toon and unlit fragments are (decision 0018). Each variant
// the engine asks a shading program for is cooked in each profile the
// toolchain names, under bgfx/cooked/ beside the source, which is where
// the shader system loads a program's cooked stages from its path. The
// cook's primary output is an index of those binaries and of the
// parameters the surface declares (surface_parameters.h), which anchors
// the stamp and which the renderer reads to register the parameters.

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "engine/core/atomic_file.h"
#include "engine/core/file_read.h"
#include "engine/renderer/shader_system.h"
#include "importer.h"
#include "surface_parameters.h"

namespace engine::tools {
namespace {

/// The engine fragment source a surface is wrapped by.
constexpr const char *kForwardSource = "pbr.fs.sc";

/// The define that has the forward pass include the authored fragment,
/// as authored_surface.sh on the include path.
constexpr const char *kAuthoredDefine = "ENGINE_SHADING_AUTHORED";

/// Exit codes: the output is not where the shader system loads the
/// surface from, the author's fragment did not compile, the cook could
/// not write, or a parameter declaration is malformed (or the source
/// could not be read for one).
constexpr int kSurfaceOutputMisplaced = 27;
constexpr int kSurfaceDidNotCompile = 28;
constexpr int kSurfaceWriteFailed = 29;
constexpr int kSurfaceParametersMalformed = 30;

/// The largest surface source the cook reads for its declarations.
constexpr std::size_t kMaxSurfaceSourceBytes = 256U * 1024U;

/// The variants the engine asks a shading program's fragment stage for:
/// the forward program and its skinned sibling, each with and without
/// the shadow and image-based sampling of a device that has the samplers
/// (forward_programs.cpp, variant_defines).
std::vector<std::vector<std::string>> surface_variants() {
  return {{}, {"PBR_FULL"}, {"SKINNED"}, {"PBR_FULL", "SKINNED"}};
}

/// "<dir>/bgfx/cooked/<file>": where the shader system looks for the
/// cooked stages of a program whose source is `inputPath`
/// (renderer::cooked_shader_base_path), at any length of path.
std::filesystem::path cooked_base(const char *inputPath) {
  const std::filesystem::path source(inputPath);
  return source.parent_path() / renderer::kCookedShaderFolder /
         source.filename();
}

/// No import setting changes a surface's cook; its profiles join the key
/// through the toolchain.
std::uint64_t
hash_surface_settings(const content::ResolvedImportSettings & /*settings*/) {
  return 0ULL;
}

/// The engine shader files the forward pass reads, so an edit to the pass
/// or an include it shares recooks every surface.
void discover_surface_dependencies(
    const DependencyQuery &query,
    std::vector<DependencyDigest> *outDependencies) {
  std::vector<std::string> paths{};
  std::vector<DependencyDigest> digests{};
  if ((query.shaders == nullptr) ||
      !fragment_cook_inputs(*query.shaders, kForwardSource, &paths) ||
      !build_dependency_digests(paths, &digests)) {
    return;
  }
  outDependencies->insert(outDependencies->end(), digests.begin(),
                          digests.end());
}

/// Writes `text` to `path` whole; false when it could not.
bool write_text(const std::filesystem::path &path, const std::string &text) {
  return core::atomic_write_file(path.string().c_str(), text.data(),
                                 text.size());
}

/// Compiles the forward pass around the author's fragment into `outputs`,
/// through a hidden scratch directory holding the fragment as
/// authored_surface.sh and the units of its declared textures as
/// authored_surface_units.sh. False after naming the source when it did
/// not compile; shaderc's message is above that line.
bool compile_surface(const CookRequest &request,
                     const std::filesystem::path &base,
                     const std::vector<SurfaceParameter> &parameters,
                     std::vector<std::string> *outputs) {
  const std::filesystem::path scratch =
      base.parent_path() / ("." + base.filename().string() + ".include");
  std::error_code ec{};
  std::filesystem::remove_all(scratch, ec);
  std::filesystem::create_directories(scratch, ec);
  std::filesystem::copy_file(request.inputPath, scratch / "authored_surface.sh",
                             std::filesystem::copy_options::overwrite_existing,
                             ec);
  bool compiled = false;
  if (!ec && write_text(scratch / "authored_surface_units.sh",
                        surface_texture_units(parameters))) {
    FragmentVariantCook cook{};
    cook.source = kForwardSource;
    cook.includeDirs = {scratch.string()};
    cook.alwaysDefined = {kAuthoredDefine};
    cook.variants = surface_variants();
    cook.outputBase = base.string();
    compiled = cook_fragment_variants(*request.shaders, cook, outputs);
  }
  std::filesystem::remove_all(scratch, ec);
  if (!compiled) {
    std::fprintf(stderr,
                 "error: the surface %s did not compile (the compiler's "
                 "message is above); its previous cook is kept\n",
                 request.inputPath);
  }
  return compiled;
}

/// The parameters the surface at `path` declares; false, after saying
/// why on stderr, when it cannot be read or a declaration is malformed.
bool read_declarations(const char *path,
                       std::vector<SurfaceParameter> *outParameters) {
  std::string text(kMaxSurfaceSourceBytes, '\0');
  std::size_t size = 0U;
  if (core::read_whole_file(path, text.data(), text.size(), &size) !=
      core::FileReadResult::Ok) {
    std::fprintf(stderr, "error: cannot read the surface %s\n", path);
    return false;
  }
  text.resize(size);
  std::string why{};
  if (!parse_surface_parameters(text, outParameters, &why)) {
    std::fprintf(stderr, "error: %s, %s\n", path, why.c_str());
    return false;
  }
  return true;
}

CookResult cook_surface(const CookRequest &request) {
  CookResult result{};
  const std::filesystem::path base = cooked_base(request.inputPath);
  const std::filesystem::path index =
      base.string() + renderer::kCookedSurfaceIndexSuffix;
  if (std::filesystem::path(request.outputPath).lexically_normal() !=
      index.lexically_normal()) {
    std::fprintf(stderr,
                 "error: a surface cooks to %s, where the shader system "
                 "loads it from, not %s\n",
                 index.generic_string().c_str(), request.outputPath);
    result.exitCode = kSurfaceOutputMisplaced;
    return result;
  }
  std::vector<SurfaceParameter> parameters{};
  if (!read_declarations(request.inputPath, &parameters)) {
    result.exitCode = kSurfaceParametersMalformed;
    return result;
  }
  std::vector<std::string> binaries{};
  if (!compile_surface(request, base, parameters, &binaries)) {
    result.exitCode = kSurfaceDidNotCompile;
    return result;
  }
  // The stamp anchors on its output file, so the primary output is a
  // deterministic index of the binaries and the declarations.
  std::vector<std::string> names{};
  names.reserve(binaries.size());
  for (const std::string &binary : binaries) {
    names.push_back(std::filesystem::path(binary).filename().string());
  }
  const std::string text = surface_index_document(names, parameters);
  if (text.empty() ||
      !core::atomic_write_file(request.outputPath, text.data(), text.size())) {
    std::fprintf(stderr, "error: cannot write %s\n", request.outputPath);
    result.exitCode = kSurfaceWriteFailed;
    return result;
  }
  std::vector<std::string> &outputs = result.outputs.paths;
  outputs.emplace_back(request.outputPath);
  outputs.insert(outputs.end(), binaries.begin(), binaries.end());
  result.summary = "cooked surface: " + std::to_string(binaries.size()) +
                   " binaries, " + std::to_string(parameters.size()) +
                   " parameters -> " + index.generic_string();
  return result;
}

} // namespace

const Importer kSurfaceImporter{"surface",
                                content::AssetTypeTag::Surface,
                                "surface-cook-3",
                                &hash_surface_settings,
                                &discover_surface_dependencies,
                                &cook_surface,
                                true,
                                true,
                                renderer::kCookedShaderFolder,
                                false};

} // namespace engine::tools

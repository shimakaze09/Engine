// Implements the authored surface importer: a .surface source holds a
// surface fragment written to the contract in the engine's surface.sh,
// and cooks into the forward pass (pbr.fs.sc) wrapped around it, as the
// engine's own toon and unlit fragments are (decision 0018). Each variant
// the engine asks a shading program for is cooked in each profile the
// toolchain names, under bgfx/cooked/ beside the source, which is where
// the shader system loads a program's cooked stages from its path. The
// cook's primary output is an index of those binaries, which anchors the
// stamp.

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "engine/core/atomic_file.h"
#include "importer.h"

namespace engine::tools {
namespace {

/// The engine fragment source a surface is wrapped by.
constexpr const char *kForwardSource = "pbr.fs.sc";

/// The define that has the forward pass include the authored fragment,
/// as authored_surface.sh on the include path.
constexpr const char *kAuthoredDefine = "ENGINE_SHADING_AUTHORED";

/// Exit codes: the output is not where the shader system loads the
/// surface from, the author's fragment did not compile, or the cook could
/// not write.
constexpr int kSurfaceOutputMisplaced = 27;
constexpr int kSurfaceDidNotCompile = 28;
constexpr int kSurfaceWriteFailed = 29;

/// The variants the engine asks a shading program's fragment stage for:
/// the forward program and its skinned sibling, each with and without
/// the shadow and image-based sampling of a device that has the samplers
/// (forward_programs.cpp, variant_defines).
std::vector<std::vector<std::string>> surface_variants() {
  return {{}, {"PBR_FULL"}, {"SKINNED"}, {"PBR_FULL", "SKINNED"}};
}

/// "<dir>/bgfx/cooked/<file>": where the shader system looks for the
/// cooked stages of a program whose source is `inputPath`.
std::filesystem::path cooked_base(const char *inputPath) {
  const std::filesystem::path source(inputPath);
  return source.parent_path() / "bgfx" / "cooked" / source.filename();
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

/// Compiles the forward pass around the author's fragment into `outputs`,
/// through a hidden scratch directory holding the fragment as
/// authored_surface.sh. False after naming the source when it did not
/// compile; shaderc's message is above that line.
bool compile_surface(const CookRequest &request,
                     const std::filesystem::path &base,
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
  if (!ec) {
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

CookResult cook_surface(const CookRequest &request) {
  CookResult result{};
  const std::filesystem::path base = cooked_base(request.inputPath);
  const std::filesystem::path index = base.string() + ".index";
  if (std::filesystem::path(request.outputPath).lexically_normal() !=
      index.lexically_normal()) {
    std::fprintf(stderr,
                 "error: a surface cooks to %s, where the shader system "
                 "loads it from, not %s\n",
                 index.generic_string().c_str(), request.outputPath);
    result.exitCode = kSurfaceOutputMisplaced;
    return result;
  }
  std::vector<std::string> binaries{};
  if (!compile_surface(request, base, &binaries)) {
    result.exitCode = kSurfaceDidNotCompile;
    return result;
  }
  // The stamp anchors on its output file, so the primary output is a
  // deterministic index of the binaries, one file name per line.
  std::string text = "# surface cook index\n";
  for (const std::string &binary : binaries) {
    text += std::filesystem::path(binary).filename().string() + "\n";
  }
  if (!core::atomic_write_file(request.outputPath, text.data(), text.size())) {
    std::fprintf(stderr, "error: cannot write %s\n", request.outputPath);
    result.exitCode = kSurfaceWriteFailed;
    return result;
  }
  result.outputs.emplace_back(request.outputPath);
  result.outputs.insert(result.outputs.end(), binaries.begin(), binaries.end());
  result.summary = "cooked surface: " + std::to_string(binaries.size()) +
                   " binaries -> " + index.generic_string();
  return result;
}

} // namespace

const Importer kSurfaceImporter{"surface",
                                content::AssetTypeTag::Surface,
                                "surface-cook-1",
                                &hash_surface_settings,
                                &discover_surface_dependencies,
                                &cook_surface,
                                true,
                                true};

} // namespace engine::tools

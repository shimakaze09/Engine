// Declares the packer's bgfx shader cook mode: manifest-
// driven shaderc invocation producing deterministic per-profile shader
// binaries certified by the shared cook-stamp machinery.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

/// Entry point for `asset_packer --shader-manifest ...`; returns the
/// process exit code (0 on success or up-to-date skip).
int run_shader_cook(int argc, char **argv);

namespace engine::tools {

/// The profiles a host cooks unless told otherwise: shaderc's DXBC needs a
/// Windows host and its DXC ships for Windows and Linux.
#if defined(_WIN32)
inline constexpr const char *kHostShaderProfiles =
    "glsl,essl,spirv,metal,dx11,dxil";
#elif defined(__APPLE__)
inline constexpr const char *kHostShaderProfiles = "glsl,essl,spirv,metal";
#else
inline constexpr const char *kHostShaderProfiles = "glsl,essl,spirv,metal,dxil";
#endif

/// The shaderc toolchain an asset cook compiles a shader with, from the
/// command line: --shaderc, --shader-include (bgfx's shader headers),
/// --engine-shaders (the engine's shader sources) and --profiles.
struct ShaderToolchain final {
  std::string shaderc{};
  std::string bgfxInclude{};
  std::string engineShaders{};
  std::string profiles = kHostShaderProfiles;
};

/// One engine fragment source cooked in several variants around an
/// author's code: `includeDirs` are searched before the engine's shaders
/// and bgfx's headers, so a file the source includes can be the author's.
struct FragmentVariantCook final {
  /// The source's file name in the engine's shader directory.
  std::string source{};
  std::vector<std::string> includeDirs{};
  /// Defined in every variant and not part of its key.
  std::vector<std::string> alwaysDefined{};
  /// Each variant's define set, which names its outputs.
  std::vector<std::vector<std::string>> variants{};
  /// Outputs are "<outputBase>.<variant key>.<profile>.bin", where the
  /// shader system looks for a program's cooked stages.
  std::string outputBase{};
};

/// `settingsHash` with the toolchain's profile list folded in, so a cook
/// that compiles shaders recooks when the profiles it cooks change.
std::uint64_t fold_shader_profiles(std::uint64_t settingsHash,
                                   const ShaderToolchain &toolchain);

/// The files a fragment cook of `source` reads besides the author's: the
/// source, the varying table, bgfx's shader header and every include
/// beside the source. False when the engine's shader directory cannot be
/// listed.
bool fragment_cook_inputs(const ShaderToolchain &toolchain,
                          const std::string &source,
                          std::vector<std::string> *outPaths);

/// Compiles every variant of `cook` in every profile of `toolchain` into
/// memory, several at a time, then writes them all, each atomically, and
/// appends their paths to `outOutputs`. False when a compile or a write
/// fails, after saying which and, for a compile, what shaderc said, which
/// is the author's to read; a failed compile writes nothing.
bool cook_fragment_variants(const ShaderToolchain &toolchain,
                            const FragmentVariantCook &cook,
                            std::vector<std::string> *outOutputs);

} // namespace engine::tools

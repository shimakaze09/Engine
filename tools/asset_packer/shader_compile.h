// Declares the packer's shader compiles: bgfx's shaderc run for every
// stage, variant and profile a cook needs, several at a time, and each
// binary corrected for the GL drivers that read it. Which compiles there
// are and where their binaries go is the cook's (shader_cook.h).

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace engine::tools {

/// One engine profile tag with its shaderc platform/profile arguments, and
/// whether the API behind it has a compute stage.
struct ShaderProfile final {
  const char *tag;
  const char *platform;
  const char *profile;
  bool compute;
};

/// The pipeline stage a shader compiles for.
enum class ShaderStage : std::uint8_t {
  Vertex,
  Fragment,
  Compute,
};

/// One shaderc run: the source and its stage, the variant's defines and
/// profile, the include directories searched in order, and the path the
/// cook commits the binary to, whose folder must exist.
struct ShaderCompile final {
  std::string shaderc{};
  std::string source{};
  std::string varying{};
  std::vector<std::string> includeDirs{};
  ShaderStage stage = ShaderStage::Fragment;
  std::vector<std::string> defines{};
  const ShaderProfile *profile = nullptr;
  std::string finalPath{};
};

/// Runs every one of `compiles` and gives their binaries in `outBinaries`,
/// in the same order. As many run at once as the machine has hardware
/// threads but one, which whoever waits on the cook keeps, and two at
/// least. Nothing stays on disk: the compiler writes beside the final
/// path, and that file is read and removed.
///
/// False when one does not compile, after printing what the compiler said
/// of it: of the first that fails in the order given, whichever failed
/// first in time, so a cook says the same thing on every run. Those after
/// it are ended or never start.
bool run_shader_compiles(const std::vector<ShaderCompile> &compiles,
                         std::vector<std::vector<char>> *outBinaries);

} // namespace engine::tools

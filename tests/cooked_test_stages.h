// Reads the stages the gpu tests cook for themselves (tests/gpu_shaders,
// cooked into the build tree by engine_test_shader_cook) and links them
// the way the shader system links a cooked program: the glsl and D3D
// profiles take their spirv sibling as the uniform table, since their own
// binaries carry none or an incomplete one.

#pragma once

#include "engine/renderer/render_device.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace engine::tests {

/// The bytes of cooked stage `output` for `profile` under `dir`; empty
/// when the file is absent or unreadable.
inline std::vector<char> read_cooked_stage(const char *dir, const char *output,
                                           const char *profile) {
  const std::filesystem::path path =
      std::filesystem::path(dir) /
      (std::string(output) + ".default." + profile + ".bin");
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return {};
  }
  return std::vector<char>((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
}

/// Whether a stage cooked for `profile` needs its spirv sibling to name
/// its uniforms.
inline bool needs_spirv_sidecar(const char *profile) noexcept {
  return (std::strcmp(profile, "glsl") == 0) ||
         (std::strcmp(profile, "dx11") == 0) ||
         (std::strcmp(profile, "dxil") == 0);
}

/// One cooked stage and, where the profile needs one, its spirv sibling;
/// `ok` is false (with the reason printed) when either is missing.
struct CookedStage final {
  std::vector<char> binary;
  std::vector<char> meta;
  bool ok = false;
};

/// Loads stage `output` for the device's cooked profile from `dir`.
inline CookedStage load_cooked_stage(const engine::renderer::RenderDevice &dev,
                                     const char *dir, const char *output) {
  const char *profile = dev.cooked_program_profile();
  CookedStage stage{};
  stage.binary = read_cooked_stage(dir, output, profile);
  const bool sidecar = needs_spirv_sidecar(profile);
  if (sidecar) {
    stage.meta = read_cooked_stage(dir, output, "spirv");
  }
  stage.ok = !stage.binary.empty() && (!sidecar || !stage.meta.empty());
  if (!stage.ok) {
    std::fprintf(stderr, "FAIL: no cooked %s for profile %s\n", output,
                 profile);
  }
  return stage;
}

} // namespace engine::tests

// Declares the tonemap pass's state: its program and the parameters it
// reads, kept by the frame pass set. The pass itself is tonemap_pass.h.

#pragma once

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// The pass's program, shared by every view. The scene sampler and the
/// exposure are REQUIRED: a dropped u_exposure upload reads as 0 and
/// blacks the frame. The rest are optional, each feature inert without
/// them: the operator (0, Reinhard, is valid), the bloom trio, which
/// u_bloomEnabled = 0 keeps inert, the adapted-exposure pair, which
/// u_autoExposure = 0 keeps inert, and the grade's pair.
struct TonemapPassResources final {
  bool available = false;
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam sceneColor{};
  ShaderParam exposure{};
  ShaderParam tonemapOperator{};
  ShaderParam bloomTexture{};
  ShaderParam bloomIntensity{};
  ShaderParam bloomEnabled{};
  ShaderParam exposureTexture{};
  ShaderParam autoExposure{};
  /// The grade's strength and cell count, and the LUT strip's sampler.
  ShaderParam grading{};
  ShaderParam gradingLut{};
  /// The second look's blend, operator, grade strength and cell count,
  /// and its LUT strip's sampler.
  ShaderParam look{};
  ShaderParam lookLut{};
};

} // namespace engine::renderer

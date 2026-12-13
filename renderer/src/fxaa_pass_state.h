// Declares the FXAA pass's state: its program and the two parameters it
// reads, kept by the frame pass set. The pass itself is fxaa_pass.h.

#pragma once

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// The pass's program, shared by every view. Both parameters are
/// REQUIRED: the input sampler, and the texel size the edge taps offset
/// by.
struct FxaaPassResources final {
  bool available = false;
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam input{};
  ShaderParam texel{};
};

} // namespace engine::renderer

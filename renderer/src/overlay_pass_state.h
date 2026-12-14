// Declares the overlay pass's state: its program and the parameters it
// reads, kept by the frame pass set. The pass itself is overlay_pass.h.

#pragma once

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// The pass's program, shared by every view. Every parameter is
/// REQUIRED: the model-view-projection, the colour and the emissive the
/// fragment stage writes, and the albedo map sampler.
struct OverlayPassResources final {
  bool available = false;
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam modelViewProjection{};
  ShaderParam color{};
  ShaderParam emissive{};
  ShaderParam albedoMap{};
};

} // namespace engine::renderer

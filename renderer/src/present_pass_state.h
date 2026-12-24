// Declares the present row's state: what player mode draws the view's
// final image onto the back buffer with, kept by the frame pass set. The
// present itself is present_pass.h.

#pragma once

#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// The present blit and its one REQUIRED parameter, the input sampler:
/// the pass is a single fullscreen sample. `program` stays invalid while
/// either is missing, which is what the present checks.
struct PresentProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam inputLoc{};
  /// One black texel, blitted in place of an image that is held back
  /// (RenderViewDesc::presents), so the device has made the blit's pipeline
  /// by the time an image shows. Invalid when the device refused it.
  DeviceTextureHandle black{};
};

} // namespace engine::renderer

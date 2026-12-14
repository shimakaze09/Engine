// Implements the overlay pass's program setup, reload and release
// declared in overlay_pass.h, kept apart from its flush so a suite that
// draws the pass links without the shader system.

#include "overlay_pass.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

namespace engine::renderer {

bool resolve_overlay_pass(OverlayPassResources &pass,
                          const RenderDevice *dev) noexcept {
  pass.available = false;
  pass.program = shader_device_program(pass.shader);
  if (pass.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  pass.modelViewProjection =
      required_param(&ok, dev, pass.program, "u_overlayModelViewProjection");
  pass.color = required_param(&ok, dev, pass.program, "u_overlayColor");
  pass.emissive = required_param(&ok, dev, pass.program, "u_overlayEmissive");
  pass.albedoMap = required_param(&ok, dev, pass.program, "u_overlayAlbedoMap");
  pass.available = ok;
  return ok;
}

bool init_overlay_pass(OverlayPassResources &pass,
                       const RenderDevice *dev) noexcept {
  pass.shader = load_configured_shader_program("overlay.vert", "overlay.frag");
  if (!resolve_overlay_pass(pass, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "overlay pass: its program is unavailable; overlay "
                      "layers are not drawn");
  }
  return pass.available;
}

void release_overlay_pass(OverlayPassResources &pass,
                          const RenderDevice *) noexcept {
  if (pass.shader != kInvalidShaderProgram) {
    destroy_shader_program(pass.shader);
  }
  pass = OverlayPassResources{};
}

} // namespace engine::renderer

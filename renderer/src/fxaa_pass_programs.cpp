// Implements the FXAA pass's program setup, reload and release declared
// in fxaa_pass.h, kept apart from its flush so a suite that draws the pass
// links without the shader system.

#include "fxaa_pass.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

namespace engine::renderer {

bool resolve_fxaa_pass(FxaaPassResources &pass,
                       const RenderDevice *dev) noexcept {
  pass.available = false;
  pass.program = shader_device_program(pass.shader);
  if (pass.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  pass.input = required_param(&ok, dev, pass.program, "u_inputTexture");
  pass.texel = required_param(&ok, dev, pass.program, "u_texelSize");
  pass.available = ok;
  return ok;
}

bool init_fxaa_pass(FxaaPassResources &pass, const RenderDevice *dev) noexcept {
  pass.shader = load_configured_shader_program("fullscreen.vert", "fxaa.frag");
  if (!resolve_fxaa_pass(pass, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "FXAA: its program is unavailable; views are drawn "
                      "without it");
  }
  return pass.available;
}

void release_fxaa_pass(FxaaPassResources &pass, const RenderDevice *) noexcept {
  if (pass.shader != kInvalidShaderProgram) {
    destroy_shader_program(pass.shader);
  }
  pass = FxaaPassResources{};
}

} // namespace engine::renderer

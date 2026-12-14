// Implements the tonemap pass's program setup, reload and release declared
// in tonemap_pass.h, kept apart from its flush so a suite that draws the
// pass links without the shader system.

#include "tonemap_pass.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

namespace engine::renderer {

bool resolve_tonemap_pass(TonemapPassResources &pass,
                          const RenderDevice *dev) noexcept {
  pass.available = false;
  pass.program = shader_device_program(pass.shader);
  if (pass.program == kInvalidDeviceProgram) {
    return false;
  }
  const DeviceProgramHandle program = pass.program;
  bool ok = true;
  pass.sceneColor = required_param(&ok, dev, program, "u_sceneColor");
  pass.exposure = required_param(&ok, dev, program, "u_exposure");
  pass.tonemapOperator = dev->shader_param(program, "u_tonemapOperator");
  pass.bloomTexture = dev->shader_param(program, "u_bloomTexture");
  pass.bloomIntensity = dev->shader_param(program, "u_bloomIntensity");
  pass.bloomEnabled = dev->shader_param(program, "u_bloomEnabled");
  pass.exposureTexture = dev->shader_param(program, "u_exposureTexture");
  pass.autoExposure = dev->shader_param(program, "u_autoExposure");
  pass.grading = dev->shader_param(program, "u_grading");
  pass.gradingLut = dev->shader_param(program, "u_gradingLut");
  pass.look = dev->shader_param(program, "u_look");
  pass.lookLut = dev->shader_param(program, "u_lookLut");
  pass.available = ok;
  return ok;
}

bool init_tonemap_pass(TonemapPassResources &pass,
                       const RenderDevice *dev) noexcept {
  pass.shader =
      load_configured_shader_program("fullscreen.vert", "tonemap.frag");
  if (pass.shader == kInvalidShaderProgram) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to load tonemap shader program");
    return false;
  }
  if (!resolve_tonemap_pass(pass, dev)) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to locate required tonemap shader uniforms");
  }
  return pass.available;
}

void release_tonemap_pass(TonemapPassResources &pass,
                          const RenderDevice *) noexcept {
  if (pass.shader != kInvalidShaderProgram) {
    destroy_shader_program(pass.shader);
  }
  pass = TonemapPassResources{};
}

} // namespace engine::renderer

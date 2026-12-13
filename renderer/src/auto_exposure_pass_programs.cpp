// Implements the auto exposure pass's program setup, reload and release
// declared in auto_exposure_pass.h, kept apart from its flush so a suite
// that draws the pass links without the shader system.

#include "auto_exposure_pass.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

#include <initializer_list>

namespace engine::renderer {

bool resolve_auto_exposure_pass(AutoExposurePassResources &pass,
                                const RenderDevice *dev) noexcept {
  pass.luminance = shader_device_program(pass.luminanceShader);
  pass.downsample = shader_device_program(pass.downsampleShader);
  pass.adapt = shader_device_program(pass.adaptShader);
  pass.available = false;
  if ((pass.luminance == kInvalidDeviceProgram) ||
      (pass.downsample == kInvalidDeviceProgram) ||
      (pass.adapt == kInvalidDeviceProgram)) {
    return false;
  }
  bool ok = true;
  pass.luminanceScene =
      required_param(&ok, dev, pass.luminance, "u_sceneColor");
  pass.downsampleInput = required_param(&ok, dev, pass.downsample, "u_input");
  pass.downsampleTexel =
      required_param(&ok, dev, pass.downsample, "u_texelSize");
  pass.adaptLuminance = required_param(&ok, dev, pass.adapt, "u_luminance");
  pass.adaptPrevious =
      required_param(&ok, dev, pass.adapt, "u_previousExposure");
  pass.adaptParams = required_param(&ok, dev, pass.adapt, "u_adapt");
  pass.available = ok;
  return ok;
}

bool init_auto_exposure_pass(AutoExposurePassResources &pass,
                             const RenderDevice *dev) noexcept {
  pass.luminanceShader =
      load_configured_shader_program("fullscreen.vert", "luminance.frag");
  // The bloom's downsample is a generic weighted average: averaging log
  // luminance down the chain yields its geometric mean.
  pass.downsampleShader = load_configured_shader_program(
      "fullscreen.vert", "bloom_downsample.frag");
  pass.adaptShader =
      load_configured_shader_program("fullscreen.vert", "exposure_adapt.frag");
  if (!resolve_auto_exposure_pass(pass, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "auto exposure: its programs are unavailable; views "
                      "use the manual exposure");
  }
  return pass.available;
}

void release_auto_exposure_pass(AutoExposurePassResources &pass,
                                const RenderDevice *) noexcept {
  for (const ShaderProgramHandle shader :
       {pass.luminanceShader, pass.downsampleShader, pass.adaptShader}) {
    if (shader != kInvalidShaderProgram) {
      destroy_shader_program(shader);
    }
  }
  pass = AutoExposurePassResources{};
}

} // namespace engine::renderer

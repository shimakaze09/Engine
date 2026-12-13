// Implements the bloom pass's program setup, reload and release declared
// in bloom_pass.h, kept apart from its flush so a suite that draws the
// pass links without the shader system.

#include "bloom_pass.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

#include <initializer_list>

namespace engine::renderer {

namespace {

/// Reads `program`'s device program and its two REQUIRED parameters: the
/// input sampler and `valueName`, without which the chain would read a
/// threshold or texel size of zero.
bool resolve_program(BloomProgram &program, const RenderDevice *dev,
                     const char *inputName, const char *valueName) noexcept {
  program.program = shader_device_program(program.shader);
  if (program.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  program.input = required_param(&ok, dev, program.program, inputName);
  program.value = required_param(&ok, dev, program.program, valueName);
  return ok;
}

} // namespace

bool resolve_bloom_pass(BloomPassResources &pass,
                        const RenderDevice *dev) noexcept {
  const bool threshold =
      resolve_program(pass.threshold, dev, "u_sceneColor", "u_threshold");
  const bool down =
      resolve_program(pass.downsample, dev, "u_input", "u_texelSize");
  const bool up = resolve_program(pass.upsample, dev, "u_input", "u_texelSize");
  pass.available = threshold && down && up;
  return pass.available;
}

bool init_bloom_pass(BloomPassResources &pass,
                     const RenderDevice *dev) noexcept {
  pass.threshold.shader =
      load_configured_shader_program("fullscreen.vert", "bloom_threshold.frag");
  pass.downsample.shader = load_configured_shader_program(
      "fullscreen.vert", "bloom_downsample.frag");
  pass.upsample.shader =
      load_configured_shader_program("fullscreen.vert", "bloom_upsample.frag");
  if (!resolve_bloom_pass(pass, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "bloom: its programs are unavailable; views are drawn "
                      "without it");
  }
  return pass.available;
}

void release_bloom_pass(BloomPassResources &pass,
                        const RenderDevice *) noexcept {
  for (BloomProgram *program :
       {&pass.threshold, &pass.downsample, &pass.upsample}) {
    if (program->shader != kInvalidShaderProgram) {
      destroy_shader_program(program->shader);
    }
  }
  pass = BloomPassResources{};
}

} // namespace engine::renderer

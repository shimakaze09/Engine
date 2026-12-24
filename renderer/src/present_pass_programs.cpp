// Implements the present row's setup, reload and release: loading the
// present blit, re-reading it after a shader reload, and destroying it.

#include "present_pass.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

namespace {

bool resolve_present(PresentProgram &present,
                     const RenderDevice *dev) noexcept {
  present.program = shader_device_program(present.shader);
  if (present.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  present.inputLoc =
      required_param(&ok, dev, present.program, "u_inputTexture");
  // The present checks the program, not a flag.
  if (!ok) {
    present.program = kInvalidDeviceProgram;
  }
  return ok;
}

} // namespace

bool init_present_program(PresentProgram &present,
                          const RenderDevice *dev) noexcept {
  if (dev == nullptr) {
    return false;
  }
  present.shader =
      load_configured_shader_program("fullscreen.vert", "present_blit.frag");
  if (present.shader == kInvalidShaderProgram) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "present blit shader not available — player-mode "
                      "backbuffer present disabled");
    return true;
  }
  if (!resolve_present(present, dev)) {
    destroy_shader_program(present.shader);
    present = PresentProgram{};
    return true;
  }
  const std::uint8_t blackTexel[4] = {0U, 0U, 0U, 255U};
  TextureDesc black{};
  black.width = 1;
  black.height = 1;
  black.pixels = blackTexel;
  present.black = dev->create_texture(black);
  return true;
}

bool resolve_present_program(PresentProgram &present,
                             const RenderDevice *dev) noexcept {
  if (dev == nullptr) {
    return false;
  }
  if ((present.shader != kInvalidShaderProgram) &&
      !resolve_present(present, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "present blit lost required uniforms on shader "
                      "reload — player-mode present disabled");
  }
  return true;
}

void release_present_program(PresentProgram &present,
                             const RenderDevice *dev) noexcept {
  if (present.shader != kInvalidShaderProgram) {
    destroy_shader_program(present.shader);
  }
  if ((present.black != kInvalidDeviceTexture) && (dev != nullptr)) {
    dev->destroy_texture(present.black);
  }
  present = PresentProgram{};
}

} // namespace engine::renderer

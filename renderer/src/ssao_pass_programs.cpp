// Implements the SSAO pass's setup, reload and release declared in
// ssao_pass.h, kept apart from its flush so a suite that draws the pass
// links without the shader system.

#include "ssao_pass.h"

#include "command_buffer_init_internal.h"
#include "command_buffer_post_resources.h"

#include "engine/core/logging.h"

#include <initializer_list>

namespace engine::renderer {

namespace {

/// Reads the occlusion program and its REQUIRED parameters.
bool resolve_occlusion_program(SsaoPassResources &pass,
                               const RenderDevice *dev) noexcept {
  pass.program = shader_device_program(pass.shader);
  const DeviceProgramHandle p = pass.program;
  if (p == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  pass.depth = required_param(&ok, dev, p, "u_gBufferDepth");
  pass.normal = required_param(&ok, dev, p, "u_gBufferNormal");
  pass.noise = required_param(&ok, dev, p, "u_noiseTexture");
  pass.projection = required_param(&ok, dev, p, "u_projection");
  // CPU-supplied inverse: shaderc's spirv path (HLSL) has no inverse()
  // intrinsic, so both shader dialects take it as input.
  pass.inverseProjection = required_param(&ok, dev, p, "u_invProjection");
  // u_viewMat, not u_view: bgfx reserves u_view as predefined.
  pass.view = required_param(&ok, dev, p, "u_viewMat");
  pass.noiseScale = required_param(&ok, dev, p, "u_noiseScale");
  pass.radius = required_param(&ok, dev, p, "u_radius");
  pass.bias = required_param(&ok, dev, p, "u_bias");
  pass.samples = required_param(&ok, dev, p, "u_samples");
  return ok;
}

/// Reads the blur program and its REQUIRED parameters.
bool resolve_blur_program(SsaoPassResources &pass,
                          const RenderDevice *dev) noexcept {
  pass.blurProgram = shader_device_program(pass.blurShader);
  const DeviceProgramHandle p = pass.blurProgram;
  if (p == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  pass.blurInput = required_param(&ok, dev, p, "u_ssaoInput");
  pass.blurTexel = required_param(&ok, dev, p, "u_texelSize");
  return ok;
}

} // namespace

bool resolve_ssao_pass(SsaoPassResources &pass,
                       const RenderDevice *dev) noexcept {
  const bool occlusion = resolve_occlusion_program(pass, dev);
  const bool blur = resolve_blur_program(pass, dev);
  pass.available =
      occlusion && blur && (pass.noiseTexture != kInvalidDeviceTexture);
  return pass.available;
}

bool init_ssao_pass(SsaoPassResources &pass, const RenderDevice *dev) noexcept {
  pass.shader = load_configured_shader_program("fullscreen.vert", "ssao.frag");
  pass.blurShader =
      load_configured_shader_program("fullscreen.vert", "ssao_blur.frag");
  if (!resolve_occlusion_program(pass, dev) ||
      !resolve_blur_program(pass, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "SSAO: its programs are unavailable; the deferred "
                      "lighting runs without occlusion");
    return false;
  }
  generate_ssao_kernel(pass.kernel, kSsaoKernelSize);
  pass.noiseTexture = create_ssao_noise_texture(dev);
  if (pass.noiseTexture == kInvalidDeviceTexture) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "SSAO: its noise texture could not be created; the "
                      "deferred lighting runs without occlusion");
    return false;
  }
  pass.available = true;
  return true;
}

void release_ssao_pass(SsaoPassResources &pass,
                       const RenderDevice *dev) noexcept {
  if ((dev != nullptr) && (pass.noiseTexture != kInvalidDeviceTexture)) {
    dev->destroy_texture(pass.noiseTexture);
  }
  for (const ShaderProgramHandle shader : {pass.shader, pass.blurShader}) {
    if (shader != kInvalidShaderProgram) {
      destroy_shader_program(shader);
    }
  }
  pass = SsaoPassResources{};
}

} // namespace engine::renderer

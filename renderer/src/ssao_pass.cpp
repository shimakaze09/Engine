// Implements the SSAO pass's flush declared in ssao_pass.h: the occlusion
// from the G-buffer's depth and normals into the view's occlusion target,
// then a blur into its blur target.

#include "ssao_pass.h"
#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_flush_internal.h"

#include "engine/math/mat4.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/pass_resources.h"

namespace engine::renderer {

namespace {

/// Uploads the camera, the sampling radius and bias, and the kernel the
/// occlusion program reads.
void upload_occlusion_params(const FrameFlushContext &ctx,
                             const SsaoPassResources &pass) noexcept {
  const RenderDevice *dev = ctx.dev;
  const BackendState &backend = ctx.backend;
  dev->set_param_mat4(pass.projection, &ctx.projMat.columns[0].x);
  math::Mat4 inverseProjection{};
  if (math::inverse(ctx.projMat, &inverseProjection)) {
    dev->set_param_mat4(pass.inverseProjection,
                        &inverseProjection.columns[0].x);
  }
  dev->set_param_mat4(pass.view, &ctx.viewMat.columns[0].x);
  // The noise texture is 4 x 4 texels, tiled across the drawable.
  const float noiseScale[2] = {static_cast<float>(ctx.drawableWidth) / 4.0F,
                               static_cast<float>(ctx.drawableHeight) / 4.0F};
  dev->set_param_vec2(pass.noiseScale, noiseScale);
  dev->set_param_f32(pass.radius, backend.cvars.ssaoRadius.get_float());
  dev->set_param_f32(pass.bias, backend.cvars.ssaoBias.get_float());
  if (dev->set_param_vec4_array != nullptr) {
    float kernel[kSsaoKernelSize * 4] = {};
    for (int i = 0; i < kSsaoKernelSize; ++i) {
      kernel[(i * 4) + 0] = pass.kernel[(i * 3) + 0];
      kernel[(i * 4) + 1] = pass.kernel[(i * 3) + 1];
      kernel[(i * 4) + 2] = pass.kernel[(i * 3) + 2];
    }
    dev->set_param_vec4_array(pass.samples, kernel, kSsaoKernelSize);
  }
}

/// Draws the occlusion into the view's occlusion target.
void draw_occlusion(const FrameFlushContext &ctx,
                    const SsaoPassResources &pass) noexcept {
  const RenderDevice *dev = ctx.dev;
  bind_pass_target(dev, pass_resource_target(ctx.passRes.ssaoTexture),
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   with_formats(kOverwriteColor, kOcclusionFormats),
                   fullscreen_post_state());
  dev->bind_program(pass.program);
  dev->bind_texture_slot(0U, pass_resource_texture(ctx.passRes.gbufferDepth));
  dev->bind_texture_slot(1U, pass_resource_texture(ctx.passRes.gbufferNormal));
  dev->bind_texture_slot(2U, pass.noiseTexture);
  dev->set_param_i32(pass.depth, 0);
  dev->set_param_i32(pass.normal, 1);
  dev->set_param_i32(pass.noise, 2);
  upload_occlusion_params(ctx, pass);
  dev->draw(ctx.backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_texture_slot(1U, kInvalidDeviceTexture);
  dev->bind_texture_slot(2U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
}

/// Blurs the occlusion into the view's blur target, averaging out the
/// noise texture's rotation pattern.
void draw_blur(const FrameFlushContext &ctx,
               const SsaoPassResources &pass) noexcept {
  const RenderDevice *dev = ctx.dev;
  bind_pass_target(dev, pass_resource_target(ctx.passRes.ssaoBlurTexture),
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   with_formats(kOverwriteColor, kOcclusionFormats));
  dev->bind_program(pass.blurProgram);
  dev->bind_texture_slot(0U, pass_resource_texture(ctx.passRes.ssaoTexture));
  dev->set_param_i32(pass.blurInput, 0);
  const float texelSize[2] = {1.0F / static_cast<float>(ctx.drawableWidth),
                              1.0F / static_cast<float>(ctx.drawableHeight)};
  dev->set_param_vec2(pass.blurTexel, texelSize);
  dev->draw(ctx.backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
}

} // namespace

bool ssao_active(const SsaoPassResources &pass,
                 const FrameFlushContext &ctx) noexcept {
  return pass.available && ctx.backend.cvars.ssao.get_bool(true);
}

DeviceTextureHandle flush_ssao_pass(FrameFlushContext &ctx,
                                    const SsaoPassResources &pass) noexcept {
  gpu_profiler_begin_pass(GpuPassId::SSAO);
  draw_occlusion(ctx, pass);
  draw_blur(ctx, pass);
  gpu_profiler_end_pass(GpuPassId::SSAO);
  return pass_resource_texture(ctx.passRes.ssaoBlurTexture);
}

} // namespace engine::renderer

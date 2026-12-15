// Implements the tonemap pass's flush declared in tonemap_pass.h: the view's
// HDR image, with bloom composited, through the adapted exposure, the
// view's exposure and display transform and its grade, into the LDR final
// target.

#include "tonemap_pass.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "pass_target.h"
#include "target_formats.h"

#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/texture_loader.h"

#include <algorithm>
#include <cstdint>

namespace engine::renderer {

namespace {

/// Binds the pass's bloom input and says whether slot 1 was bound, for the
/// caller to unbind after the draw. The program declares the bloom sampler
/// whether or not bloom runs, and Metal rejects a draw that leaves a
/// declared sampler unbound, so with bloom off it samples the fallback
/// texture (which the shader skips). `bloom` is the frame's bloom, invalid
/// when the bloom pass did not run.
bool bind_bloom(const FrameFlushContext &ctx, const TonemapPassResources &pass,
                DeviceTextureHandle bloom) noexcept {
  const RenderDevice *dev = ctx.dev;
  const bool bloomEnabled = bloom != kInvalidDeviceTexture;
  const bool bindsSlot = bloomEnabled || pass.bloomTexture.valid();
  if (bindsSlot) {
    dev->bind_texture_slot(1U, bloomEnabled ? bloom
                                            : ctx.backend.fallbackTexture2D);
  }
  if (pass.bloomTexture.valid()) {
    dev->set_param_i32(pass.bloomTexture, 1);
  }
  if (bloomEnabled && pass.bloomIntensity.valid()) {
    dev->set_param_f32(pass.bloomIntensity,
                       ctx.backend.cvars.bloomIntensity.get_float());
  }
  if (pass.bloomEnabled.valid()) {
    dev->set_param_i32(pass.bloomEnabled, bloomEnabled ? 1 : 0);
  }
  return bindsSlot;
}

/// The view's finishing settings: its own, or the cvars' when it brings
/// none, in range either way.
ViewPostSettings resolve_view_post(const BackendState &backend,
                                   const ViewPostSettings *viewPost) noexcept {
  if (viewPost != nullptr) {
    return normalize_view_post_settings(*viewPost);
  }
  ViewPostSettings settings{};
  settings.tonemap = static_cast<TonemapOperator>(
      std::clamp(backend.cvars.tonemapOperator.get_int(), 0,
                 static_cast<int>(kTonemapOperatorCount) - 1));
  settings.exposure = backend.cvars.exposure.get_float(1.0F);
  settings.gradingLut = kInvalidTextureHandle;
  return normalize_view_post_settings(settings);
}

/// Binds the grade's LUT strip at stage 3 and sets its strength and cell
/// count; a view with no usable LUT samples the fallback texture at zero
/// strength, because Metal rejects a draw that leaves a declared sampler
/// unbound.
/// One grade's LUT and strength as the shader takes them: the device
/// texture to bind (the fallback when it does not grade), the strength (0
/// when it does not) and the strip's cell count.
struct BoundGrade final {
  DeviceTextureHandle texture{};
  float strength = 0.0F;
  float cells = 0.0F;
};

BoundGrade bound_grade(const FrameFlushContext &ctx, TextureHandle handle,
                       float strength) noexcept {
  int width = 0;
  int height = 0;
  const DeviceTextureHandle lut = texture_device_handle(handle);
  const std::uint32_t cells =
      ((lut != kInvalidDeviceTexture) && texture_size(handle, &width, &height))
          ? grading_lut_cells(width, height)
          : 0U;
  const bool grades = (cells != 0U) && (strength > 0.0F);
  return BoundGrade{grades ? lut : ctx.backend.fallbackTexture2D,
                    grades ? strength : 0.0F, static_cast<float>(cells)};
}

void bind_grading(const FrameFlushContext &ctx,
                  const TonemapPassResources &pass,
                  const ViewPostSettings &post) noexcept {
  const BoundGrade grade =
      bound_grade(ctx, post.gradingLut, post.gradingStrength);
  ctx.dev->bind_texture_slot(3U, grade.texture);
  ctx.dev->set_param_i32(pass.gradingLut, 3);
  const float grading[4] = {grade.strength, grade.cells, 0.0F, 0.0F};
  ctx.dev->set_param_vec4(pass.grading, grading);
}

/// Binds the second look at stage 4: its LUT, or the fallback, and its
/// blend, operator, strength and cell count; a blend of 0 leaves it unused.
void bind_look(const FrameFlushContext &ctx, const TonemapPassResources &pass,
               const ViewPostSettings &post) noexcept {
  const BoundGrade grade =
      bound_grade(ctx, post.lookGradingLut, post.lookGradingStrength);
  ctx.dev->bind_texture_slot(4U, grade.texture);
  ctx.dev->set_param_i32(pass.lookLut, 4);
  const float look[4] = {post.lookBlend, static_cast<float>(post.lookTonemap),
                         grade.strength, grade.cells};
  ctx.dev->set_param_vec4(pass.look, look);
}

/// Binds the scene, exposure and operator inputs: the frame's adapted
/// exposure (ctx.exposure) where the auto exposure pass ran, with the
/// view's exposure as the compensation on top.
void bind_exposure(const FrameFlushContext &ctx,
                   const TonemapPassResources &pass,
                   const ViewPostSettings &post) noexcept {
  const RenderDevice *dev = ctx.dev;
  const bool autoExposureEnabled = ctx.exposure != kInvalidDeviceTexture;
  dev->bind_texture_slot(0U, post_chain_input(ctx));
  if (pass.sceneColor.valid()) {
    dev->set_param_i32(pass.sceneColor, 0);
  }
  if (pass.exposure.valid()) {
    dev->set_param_f32(pass.exposure, post.exposure);
  }
  if (pass.autoExposure.valid()) {
    dev->set_param_i32(pass.autoExposure, autoExposureEnabled ? 1 : 0);
  }
  if (pass.exposureTexture.valid()) {
    dev->bind_texture_slot(
        2U, autoExposureEnabled ? ctx.exposure : ctx.backend.fallbackTexture2D);
    dev->set_param_i32(pass.exposureTexture, 2);
  }
  if (pass.tonemapOperator.valid()) {
    dev->set_param_i32(pass.tonemapOperator, static_cast<int>(post.tonemap));
  }
}

} // namespace

void flush_tonemap_pass(FrameFlushContext &ctx,
                        const TonemapPassResources &pass,
                        const ViewPostSettings *viewPost) noexcept {
  const ViewPostSettings post = resolve_view_post(ctx.backend, viewPost);
  const RenderDevice *dev = ctx.dev;
  gpu_profiler_begin_pass(GpuPassId::Tonemap);
  bind_pass_target(dev, pass_resource_target(ctx.passRes.finalColor),
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   with_formats(kOverwriteColor, kFinalColorFormats),
                   fullscreen_post_state());
  dev->bind_program(pass.program);
  bind_exposure(ctx, pass, post);
  const bool bindsBloomSlot = bind_bloom(ctx, pass, ctx.bloom);
  const bool grades = pass.grading.valid() && pass.gradingLut.valid();
  if (grades) {
    bind_grading(ctx, pass, post);
  }
  const bool looks = pass.look.valid() && pass.lookLut.valid();
  if (looks) {
    bind_look(ctx, pass, post);
  }
  dev->draw(ctx.backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  if (bindsBloomSlot) {
    dev->bind_texture_slot(1U, kInvalidDeviceTexture);
  }
  if (pass.exposureTexture.valid()) {
    dev->bind_texture_slot(2U, kInvalidDeviceTexture);
  }
  if (grades) {
    dev->bind_texture_slot(3U, kInvalidDeviceTexture);
  }
  if (looks) {
    dev->bind_texture_slot(4U, kInvalidDeviceTexture);
  }
  dev->bind_program(kInvalidDeviceProgram);
  gpu_profiler_end_pass(GpuPassId::Tonemap);
  ctx.backend.view().fxaaApplied = false;
}

} // namespace engine::renderer

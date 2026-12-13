// Implements the auto exposure pass's flush declared in
// auto_exposure_pass.h: the scene's log luminance into the top of the
// view's chain, averaged down it, then the adaptation of last frame's
// exposure toward the average, written into the other exposure target.

#include "auto_exposure_pass.h"
#include "pass_target.h"

#include "command_buffer_flush_internal.h"
#include "command_buffer_post_resources.h"

#include "engine/math/interpolation.h"
#include "engine/renderer/gpu_profiler.h"

#include <algorithm>

namespace engine::renderer {

namespace {

/// Luminance level `to`, drawn from the one above it.
MipStep luminance_step(const AutoExposureViewTargets &targets,
                       int to) noexcept {
  return MipStep{targets.mipTargets[to], targets.widths[to],
                 targets.heights[to],    targets.mips[to - 1],
                 targets.widths[to - 1], targets.heights[to - 1]};
}

/// Writes the scene's log luminance into the top level and averages it
/// down the chain.
void draw_luminance_chain(const FrameFlushContext &ctx,
                          const AutoExposurePassResources &pass,
                          const AutoExposureViewTargets &targets) noexcept {
  const RenderDevice *dev = ctx.dev;
  const DeviceGeometryHandle geometry = ctx.backend.emptyGeometry;
  bind_pass_target(dev, targets.mipTargets[0],
                   {0, 0, targets.widths[0], targets.heights[0]},
                   fullscreen_post_state());
  dev->bind_program(pass.luminance);
  dev->bind_texture_slot(0U, post_chain_input(ctx));
  if (pass.luminanceScene.valid()) {
    dev->set_param_i32(pass.luminanceScene, 0);
  }
  dev->draw(geometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_program(pass.downsample);
  for (int i = 1; i < kLuminanceMipLevels; ++i) {
    draw_mip_step(dev, geometry, luminance_step(targets, i),
                  pass.downsampleInput, pass.downsampleTexel);
  }
}

/// Adaptation: the last luminance level's average becomes a target
/// exposure, and last frame's exposure moves toward it by the fraction an
/// exponential approach at r_auto_exposure_speed covers in the elapsed
/// frame time. A long stall is capped so one hitch does not jump straight
/// there.
void draw_exposure_adaptation(const FrameFlushContext &ctx,
                              const AutoExposurePassResources &pass,
                              AutoExposureViewTargets &targets) noexcept {
  const BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  constexpr float kMaxAdaptStepSeconds = 0.25F;
  const float speed =
      std::max(backend.cvars.autoExposureSpeed.get_float(1.5F), 0.0F);
  const float minExposure = backend.cvars.autoExposureMin.get_float(0.1F);
  const float maxExposure =
      std::max(backend.cvars.autoExposureMax.get_float(10.0F), minExposure);
  const float elapsed = std::clamp(ctx.timeSeconds - targets.lastTimeSeconds,
                                   0.0F, kMaxAdaptStepSeconds);
  targets.lastTimeSeconds = ctx.timeSeconds;
  const float adapt[4] = {math::exp_decay_factor(speed, elapsed), minExposure,
                          maxExposure, targets.valid ? 1.0F : 0.0F};
  const int next = 1 - targets.current;
  bind_pass_target(dev, targets.exposureTargets[next], {0, 0, 1, 1});
  dev->bind_program(pass.adapt);
  dev->bind_texture_slot(0U, targets.mips[kLuminanceMipLevels - 1]);
  dev->set_param_i32(pass.adaptLuminance, 0);
  dev->bind_texture_slot(1U, targets.exposures[targets.current]);
  dev->set_param_i32(pass.adaptPrevious, 1);
  dev->set_param_vec4(pass.adaptParams, adapt);
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  targets.current = next;
  targets.valid = true;
}

} // namespace

DeviceTextureHandle
flush_auto_exposure_pass(FrameFlushContext &ctx,
                         const AutoExposurePassResources &pass,
                         AutoExposureViewTargets &targets) noexcept {
  const BackendState &backend = ctx.backend;
  // The adapted exposure is read by the tonemap alone, so without the pair
  // of tonemap parameters that read it the chain stays unrendered.
  const bool enabled =
      pass.available && backend.cvars.autoExposure.get_bool(false) &&
      backend.tonemapExposureTextureLoc.valid() &&
      backend.tonemapAutoExposureLoc.valid() &&
      ensure_auto_exposure_targets(targets, ctx.dev, ctx.drawableWidth,
                                   ctx.drawableHeight);
  if (!enabled) {
    // Resuming later adapts from that frame's scene, not a stale value.
    targets.valid = false;
    return kInvalidDeviceTexture;
  }
  gpu_profiler_begin_pass(GpuPassId::AutoExposure);
  draw_luminance_chain(ctx, pass, targets);
  draw_exposure_adaptation(ctx, pass, targets);
  ctx.dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  ctx.dev->bind_texture_slot(1U, kInvalidDeviceTexture);
  ctx.dev->bind_program(kInvalidDeviceProgram);
  gpu_profiler_end_pass(GpuPassId::AutoExposure);
  return targets.exposures[targets.current];
}

} // namespace engine::renderer

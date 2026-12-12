// Implements the post chain: bloom mip pyramid, auto-exposure (average log
// luminance, then temporal adaptation on the GPU), tonemap to the LDR final
// target, optional FXAA ping-pong back into sceneColor, and back-buffer
// preparation for the editor overlay.
#include "engine/math/interpolation.h"
#include "engine/renderer/command_buffer.h"

#include "command_buffer_capture.h"
#include "command_buffer_context.h"
#include "command_buffer_ibl.h"
#include "command_buffer_math.h"
#include "command_buffer_post_resources.h"
#include "command_buffer_sky.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "engine/core/cvar.h"
#include "engine/core/debug_draw.h"
#include "engine/core/logging.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/post_process_stack.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"
#include "command_buffer_flush_internal.h"

namespace engine::renderer {

namespace {

/// Binds the tonemap pass's bloom input and says whether slot 1 was bound,
/// for the caller to unbind after the draw. The program declares the bloom
/// sampler whether or not bloom runs, and Metal rejects a draw that leaves
/// a declared sampler unbound, so with bloom off it samples the fallback
/// texture (which the shader skips).
bool bind_tonemap_bloom(const RenderDevice *dev, BackendState &backend,
                        bool bloomEnabled) noexcept {
  const bool bindsSlot = bloomEnabled || backend.tonemapBloomTextureLoc.valid();
  if (bindsSlot) {
    dev->bind_texture_slot(1U, bloomEnabled ? backend.view().bloomMipTextures[0]
                                            : backend.fallbackTexture2D);
  }
  if (backend.tonemapBloomTextureLoc.valid()) {
    dev->set_param_i32(backend.tonemapBloomTextureLoc, 1);
  }
  if (bloomEnabled && backend.tonemapBloomIntensityLoc.valid()) {
    dev->set_param_f32(backend.tonemapBloomIntensityLoc,
                       backend.cvars.bloomIntensity.get_float());
  }
  if (backend.tonemapBloomEnabledLoc.valid()) {
    dev->set_param_i32(backend.tonemapBloomEnabledLoc, bloomEnabled ? 1 : 0);
  }
  return bindsSlot;
}

/// One step down or up a mip chain: the bound program reads `input`, a
/// texture `inputWidth` x `inputHeight` texels, into `target`.
struct MipStep final {
  RenderTargetHandle target{};
  int width = 0;
  int height = 0;
  DeviceTextureHandle input{};
  int inputWidth = 0;
  int inputHeight = 0;
};

/// Draws `step` with the bound program, whose input sampler and texel-size
/// parameters are `inputLoc` and `texelLoc` (either may be absent).
void draw_mip_step(const RenderDevice *dev, const BackendState &backend,
                   const MipStep &step, const ShaderParam &inputLoc,
                   const ShaderParam &texelLoc) noexcept {
  dev->bind_render_target(step.target);
  dev->set_viewport(0, 0, step.width, step.height);
  dev->bind_texture_slot(0U, step.input);
  if (inputLoc.valid()) {
    dev->set_param_i32(inputLoc, 0);
  }
  if (texelLoc.valid()) {
    const float texelSize[2] = {1.0F / static_cast<float>(step.inputWidth),
                                1.0F / static_cast<float>(step.inputHeight)};
    dev->set_param_vec2(texelLoc, texelSize);
  }
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
}

/// Bloom mip `to`, drawn from bloom mip `from`.
MipStep bloom_step(const RenderViewResources &view, int to, int from) noexcept {
  return MipStep{view.bloomMipTargets[to],  view.bloomMipWidths[to],
                 view.bloomMipHeights[to],  view.bloomMipTextures[from],
                 view.bloomMipWidths[from], view.bloomMipHeights[from]};
}

/// Luminance mip `to`, drawn from the one above it.
MipStep luminance_step(const RenderViewResources &view, int to) noexcept {
  return MipStep{view.lumMipTargets[to],      view.lumMipWidths[to],
                 view.lumMipHeights[to],      view.lumMipTextures[to - 1],
                 view.lumMipWidths[to - 1],   view.lumMipHeights[to - 1]};
}

/// What the post chain reads as the scene: the temporal resolve while it
/// ran this frame, else the scene colour.
DeviceTextureHandle post_input(const FrameFlushContext &ctx) noexcept {
  return (ctx.postInput != kInvalidDeviceTexture)
             ? ctx.postInput
             : pass_resource_texture(ctx.passRes.sceneColor);
}

/// The state every fullscreen post draw uses: no depth, colour written,
/// nothing blended.
RenderState fullscreen_state() noexcept {
  return RenderState{DepthTest::Disabled, true, BlendMode::Disabled,
                     CullMode::Back};
}

/// Writes the scene's bright pass into the top bloom mip.
void draw_bloom_threshold(const FrameFlushContext &ctx) noexcept {
  const BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  const RenderViewResources &view = backend.view();
  dev->bind_render_target(view.bloomMipTargets[0]);
  dev->set_viewport(0, 0, view.bloomMipWidths[0], view.bloomMipHeights[0]);
  dev->apply_render_state(fullscreen_state());
  dev->bind_program(backend.bloomThresholdProgram);
  dev->bind_texture_slot(0U, post_input(ctx));
  if (backend.bloomThreshSceneColorLoc.valid()) {
    dev->set_param_i32(backend.bloomThreshSceneColorLoc, 0);
  }
  if (backend.bloomThreshThresholdLoc.valid()) {
    dev->set_param_f32(backend.bloomThreshThresholdLoc,
                       backend.cvars.bloomThreshold.get_float());
  }
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
}

/// Runs bloom when it is on and its programs and targets exist: the bright
/// pass, then down the mip chain and back up it. Returns whether it ran,
/// so the tonemap knows whether to composite it.
bool flush_bloom(FrameFlushContext &ctx) noexcept {
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  const bool available =
      (backend.bloomThresholdProgram != kInvalidDeviceProgram) &&
      (backend.bloomDownsampleProgram != kInvalidDeviceProgram) &&
      (backend.bloomUpsampleProgram != kInvalidDeviceProgram);
  if (!available || !backend.cvars.bloom.get_bool() ||
      !ensure_bloom_resources(backend, ctx.drawableWidth,
                              ctx.drawableHeight)) {
    return false;
  }
  gpu_profiler_begin_pass(GpuPassId::Bloom);
  draw_bloom_threshold(ctx);
  const RenderViewResources &view = backend.view();
  dev->bind_program(backend.bloomDownsampleProgram);
  for (int i = 1; i < BackendState::kBloomMipLevels; ++i) {
    draw_mip_step(dev, backend, bloom_step(view, i, i - 1),
                  backend.bloomDownInputLoc, backend.bloomDownTexelSizeLoc);
  }
  dev->bind_program(backend.bloomUpsampleProgram);
  for (int i = BackendState::kBloomMipLevels - 2; i >= 0; --i) {
    draw_mip_step(dev, backend, bloom_step(view, i, i + 1),
                  backend.bloomUpInputLoc, backend.bloomUpTexelSizeLoc);
  }
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
  gpu_profiler_end_pass(GpuPassId::Bloom);
  return true;
}

/// Writes the scene's log luminance into the top luminance mip and
/// averages it down the chain, re-using the bloom downsample as a generic
/// weighted average: averaging log luminance yields its geometric mean.
void draw_luminance_chain(const FrameFlushContext &ctx) noexcept {
  const BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  const RenderViewResources &view = backend.view();
  dev->bind_render_target(view.lumMipTargets[0]);
  dev->set_viewport(0, 0, view.lumMipWidths[0], view.lumMipHeights[0]);
  dev->apply_render_state(fullscreen_state());
  dev->bind_program(backend.luminanceProgram);
  dev->bind_texture_slot(0U, post_input(ctx));
  if (backend.lumSceneColorLoc.valid()) {
    dev->set_param_i32(backend.lumSceneColorLoc, 0);
  }
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  if (backend.bloomDownsampleProgram == kInvalidDeviceProgram) {
    return;
  }
  dev->bind_program(backend.bloomDownsampleProgram);
  for (int i = 1; i < BackendState::kLuminanceMipLevels; ++i) {
    draw_mip_step(dev, backend, luminance_step(view, i),
                  backend.bloomDownInputLoc, backend.bloomDownTexelSizeLoc);
  }
}

/// Adaptation: the last luminance mip's average becomes a target exposure,
/// and last frame's exposure moves toward it by the fraction an
/// exponential approach at r_auto_exposure_speed covers in the elapsed
/// frame time. A long stall is capped so one hitch does not jump straight
/// there.
void draw_exposure_adaptation(FrameFlushContext &ctx) noexcept {
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  RenderViewResources &view = backend.view();
  constexpr float kMaxAdaptStepSeconds = 0.25F;
  const float speed =
      std::max(backend.cvars.autoExposureSpeed.get_float(1.5F), 0.0F);
  const float minExposure = backend.cvars.autoExposureMin.get_float(0.1F);
  const float maxExposure =
      std::max(backend.cvars.autoExposureMax.get_float(10.0F), minExposure);
  const float elapsed =
      std::clamp(ctx.timeSeconds - view.lastExposureTimeSeconds, 0.0F,
                 kMaxAdaptStepSeconds);
  view.lastExposureTimeSeconds = ctx.timeSeconds;
  const float adapt[4] = {math::exp_decay_factor(speed, elapsed), minExposure,
                          maxExposure, view.exposureValid ? 1.0F : 0.0F};
  const int next = 1 - view.exposureCurrent;
  dev->bind_render_target(view.exposureTargets[next]);
  dev->set_viewport(0, 0, 1, 1);
  dev->bind_program(backend.exposureAdaptProgram);
  dev->bind_texture_slot(
      0U, view.lumMipTextures[BackendState::kLuminanceMipLevels - 1]);
  dev->set_param_i32(backend.adaptLuminanceLoc, 0);
  dev->bind_texture_slot(1U, view.exposureTextures[view.exposureCurrent]);
  dev->set_param_i32(backend.adaptPreviousLoc, 1);
  dev->set_param_vec4(backend.adaptParamsLoc, adapt);
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  view.exposureCurrent = next;
  view.exposureValid = true;
}

/// Runs auto exposure when it is on and every input it needs exists.
/// Returns whether it ran. The adapted exposure is consumed by tonemap
/// alone, so without the pair of tonemap parameters that read it the
/// chain stays unrendered.
bool flush_auto_exposure(FrameFlushContext &ctx) noexcept {
  BackendState &backend = ctx.backend;
  const bool enabled =
      backend.autoExposureAvailable &&
      backend.cvars.autoExposure.get_bool(false) &&
      backend.tonemapExposureTextureLoc.valid() &&
      backend.tonemapAutoExposureLoc.valid() &&
      ensure_luminance_resources(backend, ctx.drawableWidth,
                                 ctx.drawableHeight);
  if (!enabled) {
    // Resuming later adapts from that frame's scene, not a stale value.
    backend.view().exposureValid = false;
    return false;
  }
  gpu_profiler_begin_pass(GpuPassId::AutoExposure);
  draw_luminance_chain(ctx);
  draw_exposure_adaptation(ctx);
  ctx.dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  ctx.dev->bind_texture_slot(1U, kInvalidDeviceTexture);
  ctx.dev->bind_program(kInvalidDeviceProgram);
  gpu_profiler_end_pass(GpuPassId::AutoExposure);
  return true;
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
void bind_tonemap_grading(const RenderDevice *dev, const BackendState &backend,
                          const ViewPostSettings &post) noexcept {
  int width = 0;
  int height = 0;
  const DeviceTextureHandle lut = texture_device_handle(post.gradingLut);
  const std::uint32_t cells =
      ((lut != kInvalidDeviceTexture) &&
       texture_size(post.gradingLut, &width, &height))
          ? grading_lut_cells(width, height)
          : 0U;
  const bool grades = (cells != 0U) && (post.gradingStrength > 0.0F);
  dev->bind_texture_slot(3U, grades ? lut : backend.fallbackTexture2D);
  dev->set_param_i32(backend.tonemapGradingLutLoc, 3);
  const float grading[4] = {grades ? post.gradingStrength : 0.0F,
                            static_cast<float>(cells), 0.0F, 0.0F};
  dev->set_param_vec4(backend.tonemapGradingLoc, grading);
}

/// Binds the tonemap's scene, exposure and operator inputs.
void bind_tonemap_exposure(const FrameFlushContext &ctx,
                           const ViewPostSettings &post,
                           bool autoExposureEnabled) noexcept {
  const BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  dev->bind_texture_slot(0U, post_input(ctx));
  if (backend.tonemapSceneColorLocation.valid()) {
    dev->set_param_i32(backend.tonemapSceneColorLocation, 0);
  }
  if (backend.tonemapExposureLocation.valid()) {
    dev->set_param_f32(backend.tonemapExposureLocation, post.exposure);
  }
  if (backend.tonemapAutoExposureLoc.valid()) {
    dev->set_param_i32(backend.tonemapAutoExposureLoc,
                       autoExposureEnabled ? 1 : 0);
  }
  if (backend.tonemapExposureTextureLoc.valid()) {
    dev->bind_texture_slot(
        2U, autoExposureEnabled
                ? backend.view().exposureTextures[backend.view().exposureCurrent]
                : backend.fallbackTexture2D);
    dev->set_param_i32(backend.tonemapExposureTextureLoc, 2);
  }
  if (backend.tonemapOperatorLocation.valid()) {
    dev->set_param_i32(backend.tonemapOperatorLocation,
                       static_cast<int>(post.tonemap));
  }
}

/// Maps the HDR scene colour, with bloom composited, to the LDR final
/// target through the view's exposure, display transform and grade.
void flush_tonemap(FrameFlushContext &ctx, const ViewPostSettings &post,
                   bool bloomEnabled, bool autoExposureEnabled) noexcept {
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  gpu_profiler_begin_pass(GpuPassId::Tonemap);
  dev->bind_render_target(pass_resource_target(ctx.passRes.finalColor));
  dev->set_viewport(0, 0, ctx.drawableWidth, ctx.drawableHeight);
  dev->apply_render_state(fullscreen_state());
  dev->bind_program(backend.tonemapProgram);
  bind_tonemap_exposure(ctx, post, autoExposureEnabled);
  const bool bindsBloomSlot = bind_tonemap_bloom(dev, backend, bloomEnabled);
  const bool grades = backend.tonemapGradingLoc.valid() &&
                      backend.tonemapGradingLutLoc.valid();
  if (grades) {
    bind_tonemap_grading(dev, backend, post);
  }
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  if (bindsBloomSlot) {
    dev->bind_texture_slot(1U, kInvalidDeviceTexture);
  }
  if (backend.tonemapExposureTextureLoc.valid()) {
    dev->bind_texture_slot(2U, kInvalidDeviceTexture);
  }
  if (grades) {
    dev->bind_texture_slot(3U, kInvalidDeviceTexture);
  }
  dev->bind_program(kInvalidDeviceProgram);
  gpu_profiler_end_pass(GpuPassId::Tonemap);
}

/// FXAA, when on and no temporal resolve ran, pings the tonemapped image
/// back into sceneColor.
void flush_fxaa(FrameFlushContext &ctx) noexcept {
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  backend.view().fxaaApplied = false;
  // The temporal resolve already anti-aliased the frame; FXAA over it
  // would only soften it.
  if ((backend.fxaaProgram == kInvalidDeviceProgram) ||
      !backend.cvars.fxaa.get_bool() ||
      (ctx.postInput != kInvalidDeviceTexture)) {
    return;
  }
  dev->bind_render_target(pass_resource_target(ctx.passRes.sceneColor));
  dev->set_viewport(0, 0, ctx.drawableWidth, ctx.drawableHeight);
  dev->apply_render_state(fullscreen_state());
  dev->bind_program(backend.fxaaProgram);
  dev->bind_texture_slot(0U, pass_resource_texture(ctx.passRes.finalColor));
  if (backend.fxaaInputTextureLocation.valid()) {
    dev->set_param_i32(backend.fxaaInputTextureLocation, 0);
  }
  if (backend.fxaaTexelSizeLocation.valid()) {
    const float texelSize[2] = {1.0F / static_cast<float>(ctx.drawableWidth),
                                1.0F / static_cast<float>(ctx.drawableHeight)};
    dev->set_param_vec2(backend.fxaaTexelSizeLocation, texelSize);
  }
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
  backend.view().fxaaApplied = true;
}

/// Player mode: no editor overlay follows, so the final image is drawn
/// onto the back buffer here (FXAA pings back into sceneColor; otherwise
/// the tonemapped LDR target is current).
void present_final_image(const FrameFlushContext &ctx) noexcept {
  const BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  if (!backend.cvars.presentScene.get_bool(false) ||
      (backend.presentBlitProgram == kInvalidDeviceProgram)) {
    return;
  }
  dev->apply_render_state(fullscreen_state());
  dev->bind_program(backend.presentBlitProgram);
  const DeviceTextureHandle finalTexture =
      backend.view().fxaaApplied
          ? pass_resource_texture(ctx.passRes.sceneColor)
          : pass_resource_texture(ctx.passRes.finalColor);
  dev->bind_texture_slot(0U, finalTexture);
  if (backend.presentBlitInputLoc.valid()) {
    dev->set_param_i32(backend.presentBlitInputLoc, 0);
  }
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
}

} // namespace

void flush_post_chain(FrameFlushContext &ctx,
                      const ViewPostSettings *viewPost) noexcept {
  const ViewPostSettings post = resolve_view_post(ctx.backend, viewPost);
  const bool bloomEnabled = flush_bloom(ctx);
  const bool autoExposureEnabled = flush_auto_exposure(ctx);
  flush_tonemap(ctx, post, bloomEnabled, autoExposureEnabled);
  flush_fxaa(ctx);
  // Only the Game view owns the back buffer; another view's image stays
  // in its own targets for the editor to draw.
  if (!ctx.ownsBackBuffer) {
    return;
  }
  clear_back_buffer(ctx.dev);
  present_final_image(ctx);
}

void clear_back_buffer(const RenderDevice *dev) noexcept {
  // The viewport covers the back buffer, whatever size a view was rendered
  // at: a viewport of the view's size would present one corner of the
  // image, enlarged. It is the back buffer's size and not the window's,
  // which runs a frame ahead of it after a resize: on that frame a
  // window-sized viewport put the image in a corner of the old back buffer.
  std::int32_t backBufferWidth = 1;
  std::int32_t backBufferHeight = 1;
  device_back_buffer_size(dev, &backBufferWidth, &backBufferHeight);
  dev->bind_render_target(kBackBufferTarget);
  dev->set_viewport(0, 0, backBufferWidth, backBufferHeight);
  dev->clear(ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 1.0F);
  dev->apply_render_state(
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
}

} // namespace engine::renderer

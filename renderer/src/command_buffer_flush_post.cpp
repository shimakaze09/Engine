// Implements the post chain: tonemap to the LDR final target through the
// auto exposure pass's adapted exposure, with the bloom pass's chain
// composited, optional FXAA ping-pong back into sceneColor, and back-buffer
// preparation for the editor overlay.
#include "engine/renderer/command_buffer.h"
#include "pass_target.h"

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
/// texture (which the shader skips). `bloom` is the frame's bloom, invalid
/// when the bloom pass did not run.
bool bind_tonemap_bloom(const RenderDevice *dev, BackendState &backend,
                        DeviceTextureHandle bloom) noexcept {
  const bool bloomEnabled = bloom != kInvalidDeviceTexture;
  const bool bindsSlot = bloomEnabled || backend.tonemapBloomTextureLoc.valid();
  if (bindsSlot) {
    dev->bind_texture_slot(1U,
                           bloomEnabled ? bloom : backend.fallbackTexture2D);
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

/// Binds the tonemap's scene, exposure and operator inputs: the frame's
/// adapted exposure (ctx.exposure) where the auto exposure pass ran, with
/// the view's exposure as the compensation on top.
void bind_tonemap_exposure(const FrameFlushContext &ctx,
                           const ViewPostSettings &post) noexcept {
  const BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  const bool autoExposureEnabled = ctx.exposure != kInvalidDeviceTexture;
  dev->bind_texture_slot(0U, post_chain_input(ctx));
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
    dev->bind_texture_slot(2U, autoExposureEnabled ? ctx.exposure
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
void flush_tonemap(FrameFlushContext &ctx,
                   const ViewPostSettings &post) noexcept {
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  gpu_profiler_begin_pass(GpuPassId::Tonemap);
  bind_pass_target(dev, pass_resource_target(ctx.passRes.finalColor),
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   fullscreen_post_state());
  dev->bind_program(backend.tonemapProgram);
  bind_tonemap_exposure(ctx, post);
  const bool bindsBloomSlot = bind_tonemap_bloom(dev, backend, ctx.bloom);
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
  bind_pass_target(dev, pass_resource_target(ctx.passRes.sceneColor),
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   fullscreen_post_state());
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
  dev->apply_render_state(fullscreen_post_state());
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

void draw_mip_step(const RenderDevice *dev, DeviceGeometryHandle geometry,
                   const MipStep &step, const ShaderParam &inputLoc,
                   const ShaderParam &texelLoc) noexcept {
  bind_pass_target(dev, step.target, {0, 0, step.width, step.height});
  dev->bind_texture_slot(0U, step.input);
  if (inputLoc.valid()) {
    dev->set_param_i32(inputLoc, 0);
  }
  if (texelLoc.valid()) {
    const float texelSize[2] = {1.0F / static_cast<float>(step.inputWidth),
                                1.0F / static_cast<float>(step.inputHeight)};
    dev->set_param_vec2(texelLoc, texelSize);
  }
  dev->draw(geometry, PrimitiveTopology::Triangles, 0, 3);
}

void flush_post_chain(FrameFlushContext &ctx,
                      const ViewPostSettings *viewPost) noexcept {
  const ViewPostSettings post = resolve_view_post(ctx.backend, viewPost);
  flush_tonemap(ctx, post);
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
  bind_pass_target(dev, kBackBufferTarget,
                   {0, 0, backBufferWidth, backBufferHeight});
  dev->clear(ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 1.0F);
  dev->apply_render_state(
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
}

} // namespace engine::renderer

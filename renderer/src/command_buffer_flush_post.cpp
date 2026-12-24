// Implements what the post passes share, the mip-chain step bloom and auto
// exposure draw, and the Game view's present, which prepares the back
// buffer for the editor overlay and, in player mode, draws the view's
// image onto it.
#include "engine/renderer/command_buffer.h"
#include "pass_target.h"
#include "target_formats.h"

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

#include "command_buffer_flush_internal.h"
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
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"
#include "present_pass_state.h"

namespace engine::renderer {

namespace {

/// Player mode: no editor overlay follows, so the final image is drawn
/// onto the back buffer here (FXAA pings back into sceneColor; otherwise
/// the tonemapped LDR target is current), or black while the view holds
/// its image back.
void present_final_image(const FrameFlushContext &ctx,
                         const PresentProgram &present) noexcept {
  const BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  const bool heldBack = (ctx.viewDesc != nullptr) && !ctx.viewDesc->presents;
  if (!backend.cvars.presentScene.get_bool(false) ||
      (present.program == kInvalidDeviceProgram) ||
      (heldBack && (present.black == kInvalidDeviceTexture))) {
    return;
  }
  dev->apply_render_state(fullscreen_post_state());
  dev->bind_program(present.program);
  const DeviceTextureHandle finalTexture =
      backend.view().fxaaApplied
          ? pass_resource_texture(ctx.passRes.sceneColor)
          : pass_resource_texture(ctx.passRes.finalColor);
  dev->bind_texture_slot(0U, heldBack ? present.black : finalTexture);
  if (present.inputLoc.valid()) {
    dev->set_param_i32(present.inputLoc, 0);
  }
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
}

} // namespace

void draw_mip_step(const RenderDevice *dev, DeviceGeometryHandle geometry,
                   const MipStep &step, const ShaderParam &inputLoc,
                   const ShaderParam &texelLoc) noexcept {
  bind_pass_target(dev, step.target, {0, 0, step.width, step.height},
                   with_formats(kOverwriteColor, kPostChainFormats));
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

void present_view(const FrameFlushContext &ctx,
                  const PresentProgram &present) noexcept {
  clear_back_buffer(ctx.dev);
  present_final_image(ctx, present);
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
  constexpr PassAttachments kBackBuffer{.colorLoad = LoadOp::Clear,
                                        .depthLoad = LoadOp::Clear,
                                        .clearColor = {0.0F, 0.0F, 0.0F, 1.0F}};
  bind_pass_target(dev, kBackBufferTarget,
                   {0, 0, backBufferWidth, backBufferHeight}, kBackBuffer);
  dev->apply_render_state(
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
}

} // namespace engine::renderer

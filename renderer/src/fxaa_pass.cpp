// Implements the FXAA pass's flush declared in fxaa_pass.h.

#include "fxaa_pass.h"
#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_flush_internal.h"

#include "engine/renderer/pass_resources.h"

namespace engine::renderer {

bool fxaa_active(const FxaaPassResources &pass,
                 const FrameFlushContext &ctx) noexcept {
  return pass.available && ctx.backend.cvars.fxaa.get_bool();
}

void flush_fxaa_pass(FrameFlushContext &ctx,
                     const FxaaPassResources &pass) noexcept {
  if (ctx.temporallyResolved) {
    return;
  }
  const RenderDevice *dev = ctx.dev;
  bind_pass_target(dev, pass_resource_target(ctx.passRes.sceneColor),
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   with_formats(kOverwriteColor, kSceneFormats),
                   fullscreen_post_state());
  dev->bind_program(pass.program);
  dev->bind_texture_slot(0U, pass_resource_texture(ctx.passRes.finalColor));
  if (pass.input.valid()) {
    dev->set_param_i32(pass.input, 0);
  }
  if (pass.texel.valid()) {
    const float texelSize[2] = {1.0F / static_cast<float>(ctx.drawableWidth),
                                1.0F / static_cast<float>(ctx.drawableHeight)};
    dev->set_param_vec2(pass.texel, texelSize);
  }
  dev->draw(ctx.backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
  ctx.backend.view().fxaaApplied = true;
}

} // namespace engine::renderer

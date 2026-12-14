// Implements the sky pass declared in sky_pass.h: which sky model the
// view draws, and drawing it into the scene colour behind its opaque
// surfaces.

#include "sky_pass.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_sky.h"
#include "pass_target.h"
#include "target_formats.h"

#include "engine/renderer/pass_resources.h"

#include <cstdint>

namespace engine::renderer {

namespace {

/// The sky a view draws: the environment cubemap, or one of the two
/// analytic models; Hosek falls back to Preetham where its program is
/// missing.
enum class DrawnSky : std::uint8_t { None, Cubemap, Hosek, Preetham };

DrawnSky drawn_sky(const FrameFlushContext &ctx) noexcept {
  const BackendState &backend = ctx.backend;
  const SkyModel model = selected_sky_model();
  // The environment lights every sky model; only the cubemap model shows
  // it as the sky.
  if (model == SkyModel::Cubemap) {
    return (ctx.envSkyboxTexture != kInvalidDeviceTexture) ? DrawnSky::Cubemap
                                                           : DrawnSky::None;
  }
  if ((model == SkyModel::Hosek) && backend.hosekSkyAvailable) {
    return DrawnSky::Hosek;
  }
  const bool analytic =
      (model == SkyModel::Preetham) || (model == SkyModel::Hosek);
  return (analytic && backend.preethamSkyAvailable) ? DrawnSky::Preetham
                                                    : DrawnSky::None;
}

} // namespace

bool sky_drawn(const FrameFlushContext &ctx) noexcept {
  return drawn_sky(ctx) != DrawnSky::None;
}

void flush_sky_pass(FrameFlushContext &ctx) noexcept {
  const DrawnSky sky = drawn_sky(ctx);
  if ((sky == DrawnSky::None) || (ctx.deferred && !seed_scene_depth(ctx))) {
    return;
  }
  const BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  bind_pass_target(dev, pass_resource_target(ctx.passRes.sceneColor),
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   with_formats(kDrawOver, kSceneFormats));
  const float aspect = (ctx.drawableHeight > 0)
                           ? (static_cast<float>(ctx.drawableWidth) /
                              static_cast<float>(ctx.drawableHeight))
                           : 1.0F;
  const math::Mat4 projection =
      sky_projection_matrix(ctx.backend.view().camera, aspect);
  if (sky == DrawnSky::Cubemap) {
    draw_skybox(backend, dev, ctx.viewMat, projection, ctx.envSkyboxTexture,
                ctx.frameStats);
  } else if (sky == DrawnSky::Hosek) {
    draw_hosek_sky(backend, dev, ctx.viewMat, projection, ctx.lights,
                   ctx.frameStats);
  } else {
    draw_preetham_sky(backend, dev, ctx.viewMat, projection, ctx.lights,
                      ctx.frameStats);
  }
}

} // namespace engine::renderer

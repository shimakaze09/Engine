// Implements the temporal anti-aliasing pass declared in taa_pass.h.

#include "taa_pass.h"
#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_init_internal.h"
#include "command_buffer_post_resources.h"

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/renderer/pass_resources.h"

#include <initializer_list>

namespace engine::renderer {

namespace {

/// Sampler units: the frame, the previous resolve, the depth, the
/// velocity.
constexpr std::uint32_t kCurrentUnit = 0U;
constexpr std::uint32_t kHistoryUnit = 1U;
constexpr std::uint32_t kDepthUnit = 2U;
constexpr std::uint32_t kVelocityUnit = 3U;
/// The current frame's share of each resolve. One in ten is the usual
/// feedback (Karis 2014; Unreal's default is 0.04 to 0.1): with eight
/// jitter positions it converges to the pixel's coverage in a few dozen
/// frames, and a change shows within a handful.
constexpr float kCurrentWeight = 0.1F;
/// The current frame's weight where the motion is a fraction of a pixel,
/// at its largest half a pixel past a whole one. Every resolve reads the
/// history between texels there, and each read softens an edge a little,
/// so at kCurrentWeight a pixel carries the softening of about ten reads.
/// A 1D model of this resolve (Catmull-Rom history, the eight Halton
/// jitters, min/max clipping) moving an edge by 0.8 of a pixel a frame
/// puts the mean error of its edge pixels, against the same edge at rest,
/// at 0.27 of full coverage with the weight left at 0.1, and at 0.20 with
/// this weight, which takes most of the gain: 0.5 reaches 0.19 and lets
/// the jittered frame show through by half. Unreal similarly raises its
/// current weight with motion.
constexpr float kFractionalMotionWeight = 0.3F;
/// The neighbourhood box's half-width in standard deviations (Salvi's
/// variance clipping uses 1 to 1.5): wide enough to keep a converged edge,
/// narrow enough to refuse what moved.
constexpr float kClipSigmas = 1.25F;

/// (Re)creates `history`'s targets at `width` x `height`; true when both
/// exist at that size. A failed creation leaves none and returns false.
bool ensure_history(TaaViewHistory &history, const RenderDevice *dev,
                    int width, int height) noexcept {
  if ((history.width == width) && (history.height == height) &&
      (history.targets[0].value != 0U) && (history.targets[1].value != 0U)) {
    return true;
  }
  release_taa_history(history, dev);
  for (int i = 0; i < 2; ++i) {
    history.textures[i] = create_post_chain_texture(dev, width, height);
    history.targets[i] = create_post_chain_target(dev, history.textures[i]);
    if (history.targets[i].value == 0U) {
      release_taa_history(history, dev);
      core::log_message(core::LogLevel::Error, "renderer",
                        "temporal AA history could not be created; the view "
                        "is resolved without it");
      return false;
    }
  }
  history.width = width;
  history.height = height;
  return true;
}

/// The matrix from this frame's unjittered clip space into the last
/// resolved frame's: identity for a still camera, so its pixels read their
/// own history.
math::Mat4 reprojection(const TaaViewHistory &history,
                        const math::Mat4 &viewProjection) noexcept {
  math::Mat4 inverse{};
  if (!math::inverse(viewProjection, &inverse)) {
    return math::Mat4{};
  }
  return math::mul(history.previousViewProjection, inverse);
}

/// Binds the resolve's inputs. Without this frame's `velocity` the
/// sampler still holds a texture, which WebGL requires of every declared
/// sampler, and the resolve is told to reproject depth alone.
void bind_inputs(const FrameFlushContext &ctx, const TaaPassResources &pass,
                 const TaaViewHistory &history,
                 DeviceTextureHandle velocity) noexcept {
  const RenderDevice *dev = ctx.dev;
  const PassResourceId depth = current_scene_depth(ctx);
  dev->bind_texture_slot(kCurrentUnit,
                         pass_resource_texture(ctx.passRes.sceneColor));
  dev->set_param_i32(pass.currentSampler, static_cast<int>(kCurrentUnit));
  dev->bind_texture_slot(kHistoryUnit, history.textures[history.current]);
  dev->set_param_i32(pass.historySampler, static_cast<int>(kHistoryUnit));
  dev->bind_texture_slot(kDepthUnit, pass_resource_texture(depth));
  dev->set_param_i32(pass.depthSampler, static_cast<int>(kDepthUnit));
  const bool moved = velocity != kInvalidDeviceTexture;
  dev->bind_texture_slot(kVelocityUnit,
                         moved ? velocity : ctx.backend.fallbackTexture2D);
  dev->set_param_i32(pass.velocitySampler, static_cast<int>(kVelocityUnit));
  const float params[4] = {kCurrentWeight, history.valid ? 1.0F : 0.0F,
                           kClipSigmas, moved ? 1.0F : 0.0F};
  dev->set_param_vec4(pass.params, params);
  const float texel[4] = {1.0F / static_cast<float>(ctx.drawableWidth),
                          1.0F / static_cast<float>(ctx.drawableHeight),
                          kFractionalMotionWeight, 0.0F};
  dev->set_param_vec4(pass.texel, texel);
  const math::Mat4 reproject =
      reprojection(history, ctx.unjitteredViewProjection);
  dev->set_param_mat4(pass.reproject, &reproject.columns[0].x);
}

} // namespace

bool taa_active(const TaaPassResources &pass,
                const BackendState &backend) noexcept {
  return pass.available && backend.cvars.taa.get_bool(false);
}

math::Vec2 taa_view_jitter(const TaaPassResources &pass,
                           const TaaViewHistory &history,
                           const BackendState &backend, int width,
                           int height) noexcept {
  return taa_active(pass, backend) ? taa_jitter(history.frame, width, height)
                                   : math::Vec2{};
}

bool resolve_taa_pass(TaaPassResources &pass,
                      const RenderDevice *dev) noexcept {
  pass.available = false;
  pass.program = shader_device_program(pass.shader);
  if (pass.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  const DeviceProgramHandle p = pass.program;
  pass.currentSampler = required_param(&ok, dev, p, "u_taaCurrent");
  pass.historySampler = required_param(&ok, dev, p, "u_taaHistory");
  pass.depthSampler = required_param(&ok, dev, p, "u_taaDepth");
  pass.velocitySampler = required_param(&ok, dev, p, "u_taaVelocity");
  pass.params = required_param(&ok, dev, p, "u_taaParams");
  pass.texel = required_param(&ok, dev, p, "u_taaTexel");
  pass.reproject = required_param(&ok, dev, p, "u_taaReproject");
  pass.available = ok;
  return ok;
}

bool init_taa_pass(TaaPassResources &pass, const RenderDevice *dev) noexcept {
  pass.shader = load_configured_shader_program("fullscreen.vert", "taa.frag");
  if (!resolve_taa_pass(pass, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "temporal AA: its program is unavailable; r_taa has "
                      "no effect");
  }
  return pass.available;
}

void release_taa_pass(TaaPassResources &pass, const RenderDevice *) noexcept {
  if (pass.shader != kInvalidShaderProgram) {
    destroy_shader_program(pass.shader);
  }
  pass = TaaPassResources{};
}

void release_taa_history(TaaViewHistory &history,
                         const RenderDevice *dev) noexcept {
  for (int i = 0; i < 2; ++i) {
    if ((dev != nullptr) && (history.targets[i].value != 0U)) {
      dev->destroy_render_target(history.targets[i]);
    }
    if ((dev != nullptr) && (history.textures[i] != kInvalidDeviceTexture)) {
      dev->destroy_texture(history.textures[i]);
    }
  }
  history = TaaViewHistory{};
}

DeviceTextureHandle flush_taa_pass(FrameFlushContext &ctx,
                                   const TaaPassResources &pass,
                                   TaaViewHistory &history,
                                   DeviceTextureHandle velocity) noexcept {
  const std::uint64_t frame = ctx.backend.view().renderedFrames;
  if (!ensure_history(history, ctx.dev, ctx.drawableWidth,
                      ctx.drawableHeight)) {
    history.valid = false;
    return kInvalidDeviceTexture;
  }
  // A view the pass skipped a frame of starts again from its own frame.
  if (history.resolvedFrame + 1U != frame) {
    history.valid = false;
  }
  const RenderDevice *dev = ctx.dev;
  const int next = 1 - history.current;
  bind_pass_target(dev, history.targets[next],
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   with_formats(kOverwriteColor, kPostChainFormats),
                   RenderState{DepthTest::Disabled, true, BlendMode::Disabled,
                               CullMode::Back});
  dev->bind_program(pass.program);
  bind_inputs(ctx, pass, history, velocity);
  dev->draw(ctx.backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  for (const std::uint32_t unit :
       {kCurrentUnit, kHistoryUnit, kDepthUnit, kVelocityUnit}) {
    dev->bind_texture_slot(unit, kInvalidDeviceTexture);
  }
  dev->bind_program(kInvalidDeviceProgram);
  history.previousViewProjection = ctx.unjitteredViewProjection;
  history.current = next;
  history.valid = true;
  history.resolvedFrame = frame;
  ++history.frame;
  return history.textures[next];
}

} // namespace engine::renderer

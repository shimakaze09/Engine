// Implements the motion blur pass declared in motion_blur_pass.h.

#include "motion_blur_pass.h"
#include "pass_target.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_init_internal.h"
#include "command_buffer_post_resources.h"
#include "target_formats.h"
#include "view_textures.h"

#include "engine/core/logging.h"
#include "engine/math/mat4.h"
#include "engine/renderer/pass_resources.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>

namespace engine::renderer {

namespace {

/// Sampler units, one per sampler across the stages: the colour (gather)
/// or the tiles (neighbourhood stage) at 0, the depth at 1, the velocity
/// at 2 and the neighbourhoods at 3, as motion_blur_common.sh and each
/// stage's shader declare them.
constexpr std::uint32_t kUnit0 = 0U;
constexpr std::uint32_t kUnit1 = 1U;
constexpr std::uint32_t kUnit2 = 2U;
constexpr std::uint32_t kUnit3 = 3U;

/// Which parameters a stage's program must expose.
enum StageParams : std::uint32_t {
  kColor = 1U << 0U,
  kDepth = 1U << 1U,
  kVelocity = 1U << 2U,
  kTiles = 1U << 3U,
  kNeighbor = 1U << 4U,
  kMotion = 1U << 5U,
  kProjection = 1U << 6U,
};

ShaderParam param_if(bool *ok, const RenderDevice *dev, DeviceProgramHandle p,
                     std::uint32_t wanted, std::uint32_t bit,
                     const char *name) noexcept {
  return ((wanted & bit) != 0U) ? required_param(ok, dev, p, name)
                                : ShaderParam{};
}

bool resolve_program(MotionBlurProgram &program, const RenderDevice *dev,
                     std::uint32_t wanted) noexcept {
  program.program = shader_device_program(program.shader);
  if (program.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  const DeviceProgramHandle p = program.program;
  program.tileTexel = required_param(&ok, dev, p, "u_mbTileTexel");
  program.color = param_if(&ok, dev, p, wanted, kColor, "u_mbColor");
  program.depth = param_if(&ok, dev, p, wanted, kDepth, "u_mbDepth");
  program.velocity = param_if(&ok, dev, p, wanted, kVelocity, "u_mbVelocity");
  program.tiles = param_if(&ok, dev, p, wanted, kTiles, "u_mbTiles");
  program.neighbor = param_if(&ok, dev, p, wanted, kNeighbor, "u_mbNeighbor");
  program.reproject = param_if(&ok, dev, p, wanted, kMotion, "u_mbReproject");
  program.params = param_if(&ok, dev, p, wanted, kMotion, "u_mbParams");
  program.texel = param_if(&ok, dev, p, wanted, kMotion, "u_mbTexel");
  program.inverseProjection = param_if(&ok, dev, p, wanted, kProjection,
                                       "u_mbInverseProjection");
  return ok;
}

DeviceTextureHandle create_tile_texture(const RenderDevice *dev, int width,
                                        int height) noexcept {
  TextureDesc desc{};
  desc.format = kPostChainFormats.colors[0];
  desc.width = width;
  desc.height = height;
  desc.filter = TextureFilter::Nearest;
  return (dev->create_texture != nullptr) ? dev->create_texture(desc)
                                          : kInvalidDeviceTexture;
}

int tile_count(int pixels) noexcept {
  return std::max(1, (pixels + kMotionBlurTilePixels - 1) /
                         kMotionBlurTilePixels);
}

/// (Re)creates `targets` for `ctx`'s view at its drawable size; true when
/// all exist at that size. A failed creation leaves none. The blurred image
/// is a view texture held for the post input's lifetime.
bool ensure_targets(MotionBlurViewTargets &targets,
                    const FrameFlushContext &ctx) noexcept {
  const RenderDevice *dev = ctx.dev;
  const int width = ctx.drawableWidth;
  const int height = ctx.drawableHeight;
  if ((targets.width == width) && (targets.height == height) &&
      (targets.fullTarget.value != 0U)) {
    return true;
  }
  release_motion_blur_targets(targets, dev);
  targets.tiles = create_tile_texture(dev, tile_count(width), tile_count(height));
  targets.tilesTarget = create_post_chain_target(dev, targets.tiles);
  targets.neighbor =
      create_tile_texture(dev, tile_count(width), tile_count(height));
  targets.neighborTarget = create_post_chain_target(dev, targets.neighbor);
  targets.view = ctx.backend.currentView;
  targets.fullLifetime = frame_pass_set_lifetime(ctx.backend.framePasses,
                                                 FrameResource::PostInput);
  targets.full =
      acquire_view_texture(targets.view, post_chain_texture_desc(width, height),
                           targets.fullLifetime);
  targets.fullTarget = create_post_chain_target(dev, targets.full);
  if ((targets.tilesTarget.value == 0U) ||
      (targets.neighborTarget.value == 0U) ||
      (targets.fullTarget.value == 0U)) {
    release_motion_blur_targets(targets, dev);
    core::log_message(core::LogLevel::Error, "renderer",
                      "motion blur targets could not be created; the view "
                      "is drawn without it");
    return false;
  }
  targets.width = width;
  targets.height = height;
  return true;
}

/// What every stage of one view's pass shares.
struct MotionBlurFrame final {
  const FrameFlushContext *ctx = nullptr;
  const ViewMotion *motion = nullptr;
  float params[4] = {};
  float texel[4] = {};
  float tileTexel[4] = {};
  math::Mat4 inverseProjection{};
  DeviceTextureHandle depth{};
  DeviceTextureHandle velocity{};
};

MotionBlurFrame make_frame(const FrameFlushContext &ctx,
                           const MotionBlur &settings,
                           const ViewMotion &motion) noexcept {
  const MotionBlur blur = clamp_motion_blur(settings);
  const auto width = static_cast<float>(ctx.drawableWidth);
  const auto height = static_cast<float>(ctx.drawableHeight);
  MotionBlurFrame frame{};
  frame.ctx = &ctx;
  frame.motion = &motion;
  frame.params[0] = blur.shutter;
  frame.params[1] = std::min(blur.maxBlur * width, kMotionBlurMaxPixels);
  frame.params[3] = (motion.velocity != kInvalidDeviceTexture) ? 1.0F : 0.0F;
  frame.texel[0] = 1.0F / width;
  frame.texel[1] = 1.0F / height;
  frame.texel[2] = width;
  frame.texel[3] = height;
  frame.tileTexel[0] = 1.0F / static_cast<float>(tile_count(ctx.drawableWidth));
  frame.tileTexel[1] =
      1.0F / static_cast<float>(tile_count(ctx.drawableHeight));
  frame.tileTexel[2] = static_cast<float>(kMotionBlurTilePixels);
  if (!math::inverse(ctx.projMat, &frame.inverseProjection)) {
    frame.inverseProjection = math::Mat4{};
  }
  frame.depth = pass_resource_texture(current_scene_depth(ctx));
  // A sampler the stage declares holds a texture even when unread, as
  // WebGL requires.
  frame.velocity = (motion.velocity != kInvalidDeviceTexture)
                       ? motion.velocity
                       : ctx.backend.fallbackTexture2D;
  return frame;
}

void bind_sampler(const RenderDevice *dev, ShaderParam param,
                  std::uint32_t unit, DeviceTextureHandle texture) noexcept {
  if (param.valid()) {
    dev->bind_texture_slot(unit, texture);
    dev->set_param_i32(param, static_cast<int>(unit));
  }
}

/// The textures a stage reads besides the depth and velocity, each bound
/// only where the stage's program declares it.
struct StageInputs final {
  DeviceTextureHandle color{};
  DeviceTextureHandle tiles{};
  DeviceTextureHandle neighbor{};
};

/// Targets `target` at `width` x `height`, binds `program` with every
/// uniform and texture it reads, then draws it. Textures are bound after
/// the target and parameters after the program, which both backends
/// require.
void draw_stage(const MotionBlurFrame &frame, const MotionBlurProgram &program,
                const StageInputs &inputs, RenderTargetHandle target,
                int width, int height) noexcept {
  const RenderDevice *dev = frame.ctx->dev;
  bind_pass_target(dev, target, {0, 0, width, height},
                   with_formats(kOverwriteColor, kPostChainFormats),
                   RenderState{DepthTest::Disabled, true, BlendMode::Disabled,
                               CullMode::Back});
  dev->bind_program(program.program);
  dev->set_param_vec4(program.tileTexel, frame.tileTexel);
  if (program.params.valid()) {
    dev->set_param_mat4(program.reproject,
                        &frame.motion->reprojection.columns[0].x);
    dev->set_param_vec4(program.params, frame.params);
    dev->set_param_vec4(program.texel, frame.texel);
  }
  if (program.inverseProjection.valid()) {
    dev->set_param_mat4(program.inverseProjection,
                        &frame.inverseProjection.columns[0].x);
  }
  bind_sampler(dev, program.velocity, kUnit2, frame.velocity);
  bind_sampler(dev, program.depth, kUnit1, frame.depth);
  bind_sampler(dev, program.color, kUnit0, inputs.color);
  bind_sampler(dev, program.tiles, kUnit0, inputs.tiles);
  bind_sampler(dev, program.neighbor, kUnit3, inputs.neighbor);
  dev->draw(frame.ctx->backend.emptyGeometry, PrimitiveTopology::Triangles, 0,
            3);
  for (const std::uint32_t unit : {kUnit0, kUnit1, kUnit2, kUnit3}) {
    dev->bind_texture_slot(unit, kInvalidDeviceTexture);
  }
  dev->bind_program(kInvalidDeviceProgram);
}

bool resolve_motion_blur_pass_programs(MotionBlurPassResources &pass,
                                       const RenderDevice *dev) noexcept {
  const bool tiles =
      resolve_program(pass.tiles, dev, kDepth | kVelocity | kMotion);
  const bool neighbor = resolve_program(pass.neighbor, dev, kTiles);
  const bool gather = resolve_program(
      pass.gather, dev,
      kColor | kDepth | kVelocity | kNeighbor | kMotion | kProjection);
  return tiles && neighbor && gather;
}

} // namespace

bool init_motion_blur_pass(MotionBlurPassResources &pass,
                           const RenderDevice *dev) noexcept {
  pass.tiles.shader = load_configured_shader_program(
      "fullscreen.vert", "motion_blur_tiles.frag");
  pass.neighbor.shader = load_configured_shader_program(
      "fullscreen.vert", "motion_blur_neighbor.frag");
  pass.gather.shader = load_configured_shader_program(
      "fullscreen.vert", "motion_blur_gather.frag");
  pass.available = (pass.tiles.shader != kInvalidShaderProgram) &&
                   (pass.neighbor.shader != kInvalidShaderProgram) &&
                   (pass.gather.shader != kInvalidShaderProgram) &&
                   resolve_motion_blur_pass_programs(pass, dev);
  if (!pass.available) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "motion blur: its programs are unavailable; views are "
                      "drawn without it");
  }
  return pass.available;
}

bool resolve_motion_blur_pass(MotionBlurPassResources &pass,
                              const RenderDevice *dev) noexcept {
  pass.available = (pass.tiles.shader != kInvalidShaderProgram) &&
                   (pass.neighbor.shader != kInvalidShaderProgram) &&
                   (pass.gather.shader != kInvalidShaderProgram) &&
                   resolve_motion_blur_pass_programs(pass, dev);
  return pass.available;
}

void release_motion_blur_pass(MotionBlurPassResources &pass,
                              const RenderDevice *) noexcept {
  for (MotionBlurProgram *program :
       {&pass.tiles, &pass.neighbor, &pass.gather}) {
    if (program->shader != kInvalidShaderProgram) {
      destroy_shader_program(program->shader);
    }
  }
  pass = MotionBlurPassResources{};
}

void release_motion_blur_targets(MotionBlurViewTargets &targets,
                                 const RenderDevice *dev) noexcept {
  if (dev != nullptr) {
    for (RenderTargetHandle target :
         {targets.tilesTarget, targets.neighborTarget, targets.fullTarget}) {
      if (target.value != 0U) {
        dev->destroy_render_target(target);
      }
    }
    for (DeviceTextureHandle texture : {targets.tiles, targets.neighbor}) {
      if (texture != kInvalidDeviceTexture) {
        dev->destroy_texture(texture);
      }
    }
  }
  release_view_texture(targets.view, targets.full, targets.fullLifetime);
  targets = MotionBlurViewTargets{};
}

bool motion_blur_active(const MotionBlurPassResources &pass,
                        const ViewPostSettings *post) noexcept {
  return pass.available && (post != nullptr) && post->motionBlur.enabled;
}

DeviceTextureHandle flush_motion_blur_pass(FrameFlushContext &ctx,
                                           const MotionBlurPassResources &pass,
                                           MotionBlurViewTargets &targets,
                                           const ViewPostSettings *post,
                                           DeviceTextureHandle input) noexcept {
  if (!motion_blur_active(pass, post) || !ctx.motion.measured ||
      !ctx.backend.view().followsLastImage || !ensure_targets(targets, ctx)) {
    return input;
  }
  const MotionBlurFrame frame = make_frame(ctx, post->motionBlur, ctx.motion);
  const int tilesWide = tile_count(ctx.drawableWidth);
  const int tilesHigh = tile_count(ctx.drawableHeight);
  draw_stage(frame, pass.tiles, StageInputs{}, targets.tilesTarget, tilesWide,
             tilesHigh);
  draw_stage(frame, pass.neighbor, StageInputs{{}, targets.tiles, {}},
             targets.neighborTarget, tilesWide, tilesHigh);
  draw_stage(frame, pass.gather, StageInputs{input, {}, targets.neighbor},
             targets.fullTarget, ctx.drawableWidth, ctx.drawableHeight);
  return targets.full;
}

} // namespace engine::renderer

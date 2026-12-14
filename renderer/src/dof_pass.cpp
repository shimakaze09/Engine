// Implements the depth-of-field pass declared in dof_pass.h.

#include "dof_pass.h"
#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_init_internal.h"
#include "command_buffer_post_resources.h"
#include "view_textures.h"

#include "engine/core/logging.h"
#include "engine/math/mat4.h"
#include "engine/renderer/pass_resources.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>

namespace engine::renderer {

namespace {

/// Sampler units: the image (or the prefiltered half), the depth, the
/// gathered bokeh.
constexpr std::uint32_t kSourceUnit = 0U;
constexpr std::uint32_t kDepthUnit = 1U;
constexpr std::uint32_t kBokehUnit = 2U;

bool resolve_program(DofProgram &program, const RenderDevice *dev,
                     bool depth, bool bokeh, bool texel,
                     bool projection) noexcept {
  program.program = shader_device_program(program.shader);
  if (program.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  const DeviceProgramHandle p = program.program;
  program.source = required_param(&ok, dev, p, "u_dofSource");
  program.lens = required_param(&ok, dev, p, "u_dofLens");
  program.depth = depth ? required_param(&ok, dev, p, "u_dofDepth")
                        : ShaderParam{};
  program.bokeh = bokeh ? required_param(&ok, dev, p, "u_dofBokeh")
                        : ShaderParam{};
  program.texel = texel ? required_param(&ok, dev, p, "u_dofTexel")
                        : ShaderParam{};
  program.inverseProjection =
      projection ? required_param(&ok, dev, p, "u_dofInvProjection")
                 : ShaderParam{};
  return ok;
}

/// (Re)creates `targets` for `ctx`'s view at its drawable size; true when
/// all exist at that size. A failed creation leaves none. The composite is
/// a view texture held for the post input's lifetime.
bool ensure_targets(DofViewTargets &targets,
                    const FrameFlushContext &ctx) noexcept {
  const RenderDevice *dev = ctx.dev;
  const int width = ctx.drawableWidth;
  const int height = ctx.drawableHeight;
  if ((targets.width == width) && (targets.height == height) &&
      (targets.fullTarget.value != 0U)) {
    return true;
  }
  release_dof_targets(targets, dev);
  const int halfWidth = std::max(1, width / 2);
  const int halfHeight = std::max(1, height / 2);
  for (int i = 0; i < 2; ++i) {
    targets.half[i] = create_post_chain_texture(dev, halfWidth, halfHeight);
    targets.halfTargets[i] = create_post_chain_target(dev, targets.half[i]);
  }
  targets.view = ctx.backend.currentView;
  targets.fullLifetime = frame_pass_set_lifetime(ctx.backend.framePasses,
                                                 FrameResource::PostInput);
  targets.full =
      acquire_view_texture(targets.view, post_chain_texture_desc(width, height),
                           targets.fullLifetime);
  targets.fullTarget = create_post_chain_target(dev, targets.full);
  if ((targets.halfTargets[0].value == 0U) ||
      (targets.halfTargets[1].value == 0U) ||
      (targets.fullTarget.value == 0U)) {
    release_dof_targets(targets, dev);
    core::log_message(core::LogLevel::Error, "renderer",
                      "depth of field targets could not be created; the "
                      "view is drawn sharp");
    return false;
  }
  targets.width = width;
  targets.height = height;
  return true;
}

/// What every stage of one view's pass shares.
struct DofFrame final {
  const FrameFlushContext *ctx = nullptr;
  float lens[4] = {};
  math::Mat4 inverseProjection{};
  DeviceTextureHandle depth{};
};

/// Binds `program` and the uniforms every stage reads, and targets `target`
/// at `width` x `height`.
void begin_stage(const DofFrame &frame, const DofProgram &program,
                 RenderTargetHandle target, int width, int height) noexcept {
  const RenderDevice *dev = frame.ctx->dev;
  bind_pass_target(dev, target, {0, 0, width, height},
                   with_formats(kOverwriteColor, kPostChainFormats),
                   RenderState{DepthTest::Disabled, true, BlendMode::Disabled,
                               CullMode::Back});
  dev->bind_program(program.program);
  dev->set_param_i32(program.source, static_cast<int>(kSourceUnit));
  dev->set_param_vec4(program.lens, frame.lens);
  if (program.depth.valid()) {
    dev->bind_texture_slot(kDepthUnit, frame.depth);
    dev->set_param_i32(program.depth, static_cast<int>(kDepthUnit));
  }
  if (program.inverseProjection.valid()) {
    dev->set_param_mat4(program.inverseProjection,
                        &frame.inverseProjection.columns[0].x);
  }
}

void set_texel(const DofFrame &frame, const DofProgram &program, int width,
               int height) noexcept {
  const float texel[4] = {1.0F / static_cast<float>(width),
                          1.0F / static_cast<float>(height), 0.0F, 0.0F};
  frame.ctx->dev->set_param_vec4(program.texel, texel);
}

void draw_and_unbind(const FrameFlushContext &ctx) noexcept {
  const RenderDevice *dev = ctx.dev;
  dev->draw(ctx.backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  for (const std::uint32_t unit : {kSourceUnit, kDepthUnit, kBokehUnit}) {
    dev->bind_texture_slot(unit, kInvalidDeviceTexture);
  }
  dev->bind_program(kInvalidDeviceProgram);
}

/// The lens uniform and the matrix depth is unprojected by, or false when
/// the view's projection does not invert.
bool make_frame(const FrameFlushContext &ctx, const DepthOfField &dof,
                DofFrame *out) noexcept {
  const CircleOfConfusion coc =
      circle_of_confusion(dof, ctx.drawableHeight);
  out->ctx = &ctx;
  out->lens[0] = coc.scale;
  out->lens[1] = coc.focusDistance;
  out->lens[2] =
      kMaxBokehRadiusFraction * static_cast<float>(ctx.drawableHeight);
  out->depth = pass_resource_texture(current_scene_depth(ctx));
  return (coc.scale > 0.0F) &&
         math::inverse(ctx.projMat, &out->inverseProjection);
}

} // namespace

/// Re-reads each program's parameters; false when one is gone.
bool resolve_dof_programs(DofPassResources &pass,
                          const RenderDevice *dev) noexcept {
  const bool prefilter =
      resolve_program(pass.prefilter, dev, true, false, true, true);
  const bool bokeh =
      resolve_program(pass.bokeh, dev, false, false, true, false);
  const bool composite =
      resolve_program(pass.composite, dev, true, true, false, true);
  return prefilter && bokeh && composite;
}

bool resolve_dof_pass(DofPassResources &pass,
                      const RenderDevice *dev) noexcept {
  pass.available = (pass.prefilter.shader != kInvalidShaderProgram) &&
                   (pass.bokeh.shader != kInvalidShaderProgram) &&
                   (pass.composite.shader != kInvalidShaderProgram) &&
                   resolve_dof_programs(pass, dev);
  return pass.available;
}

bool init_dof_pass(DofPassResources &pass, const RenderDevice *dev) noexcept {
  pass.prefilter.shader =
      load_configured_shader_program("fullscreen.vert", "dof_prefilter.frag");
  pass.bokeh.shader =
      load_configured_shader_program("fullscreen.vert", "dof_bokeh.frag");
  pass.composite.shader =
      load_configured_shader_program("fullscreen.vert", "dof_composite.frag");
  if (!resolve_dof_pass(pass, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "depth of field: its programs are unavailable; "
                      "views are drawn sharp");
  }
  return pass.available;
}

void release_dof_pass(DofPassResources &pass, const RenderDevice *) noexcept {
  for (DofProgram *program : {&pass.prefilter, &pass.bokeh, &pass.composite}) {
    if (program->shader != kInvalidShaderProgram) {
      destroy_shader_program(program->shader);
    }
  }
  pass = DofPassResources{};
}

void release_dof_targets(DofViewTargets &targets,
                         const RenderDevice *dev) noexcept {
  if (dev != nullptr) {
    for (int i = 0; i < 2; ++i) {
      if (targets.halfTargets[i].value != 0U) {
        dev->destroy_render_target(targets.halfTargets[i]);
      }
      if (targets.half[i] != kInvalidDeviceTexture) {
        dev->destroy_texture(targets.half[i]);
      }
    }
    if (targets.fullTarget.value != 0U) {
      dev->destroy_render_target(targets.fullTarget);
    }
  }
  release_view_texture(targets.view, targets.full, targets.fullLifetime);
  targets = DofViewTargets{};
}

bool dof_active(const DofPassResources &pass,
                const ViewPostSettings *post) noexcept {
  return pass.available && (post != nullptr) && post->depthOfField.enabled;
}

DeviceTextureHandle flush_dof_pass(FrameFlushContext &ctx,
                                   const DofPassResources &pass,
                                   DofViewTargets &targets,
                                   const ViewPostSettings *post,
                                   DeviceTextureHandle input) noexcept {
  DofFrame frame{};
  if (!dof_active(pass, post) || !make_frame(ctx, post->depthOfField, &frame) ||
      !ensure_targets(targets, ctx)) {
    return input;
  }
  const RenderDevice *dev = ctx.dev;
  const int halfWidth = std::max(1, ctx.drawableWidth / 2);
  const int halfHeight = std::max(1, ctx.drawableHeight / 2);
  begin_stage(frame, pass.prefilter, targets.halfTargets[0], halfWidth,
              halfHeight);
  dev->bind_texture_slot(kSourceUnit, input);
  set_texel(frame, pass.prefilter, ctx.drawableWidth, ctx.drawableHeight);
  draw_and_unbind(ctx);
  begin_stage(frame, pass.bokeh, targets.halfTargets[1], halfWidth,
              halfHeight);
  dev->bind_texture_slot(kSourceUnit, targets.half[0]);
  set_texel(frame, pass.bokeh, halfWidth, halfHeight);
  draw_and_unbind(ctx);
  begin_stage(frame, pass.composite, targets.fullTarget, ctx.drawableWidth,
              ctx.drawableHeight);
  dev->bind_texture_slot(kSourceUnit, input);
  dev->bind_texture_slot(kBokehUnit, targets.half[1]);
  dev->set_param_i32(pass.composite.bokeh, static_cast<int>(kBokehUnit));
  draw_and_unbind(ctx);
  return targets.full;
}

} // namespace engine::renderer

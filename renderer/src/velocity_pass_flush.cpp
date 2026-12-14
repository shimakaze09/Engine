// Implements the velocity pass declared in velocity_pass.h: drawing a
// view's moved opaque draws into its velocity target.

#include "pass_target.h"
#include "velocity_pass.h"

#include "alpha_mask.h"
#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_post_resources.h"
#include "mesh_draw.h"
#include "target_formats.h"

#include "engine/core/logging.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/material.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"

#include <cstdio>

namespace engine::renderer {

namespace {

/// The velocity target starts from no motion, which the pixels no moving
/// surface covers keep.
constexpr PassAttachments kVelocityClear{.colorLoad = LoadOp::Clear,
                                         .formats = &kVelocityFormats};

/// The sampler units the scene depth and a MASKED draw's opacity mask
/// are read from.
constexpr std::uint32_t kDepthUnit = 0U;
constexpr std::uint32_t kMaskUnit = 1U;
constexpr std::uint32_t kNoPalette = 0xFFFFFFFFU;

/// What every draw of one view's pass shares.
struct VelocityFrame final {
  math::Mat4 view{};
  math::Mat4 projection{};
  math::Mat4 currentViewProjection{};
  math::Mat4 previousViewProjection{};
  math::Mat4 inverseProjection{};
  float texel[4] = {0.0F, 0.0F, 0.0F, 0.0F};
};

/// (Re)creates `target` at `width` x `height`; true when it exists at that
/// size. A size the device could not create it at is not tried again.
bool ensure_target(VelocityViewTarget &target, const RenderDevice *dev,
                   int width, int height) noexcept {
  if ((target.target.value != 0U) && (target.width == width) &&
      (target.height == height)) {
    return true;
  }
  if (((target.failedWidth == width) && (target.failedHeight == height)) ||
      (dev->create_texture == nullptr)) {
    return false;
  }
  release_velocity_target(target, dev);
  TextureDesc desc{};
  desc.format = kVelocityFormats.colors[0];
  desc.width = width;
  desc.height = height;
  desc.filter = TextureFilter::Nearest;
  target.texture = dev->create_texture(desc);
  target.target = create_post_chain_target(dev, target.texture);
  if (target.target.value == 0U) {
    release_velocity_target(target, dev);
    target.failedWidth = width;
    target.failedHeight = height;
    char message[128] = {};
    std::snprintf(message, sizeof(message),
                  "velocity target could not be created at %dx%d; temporal "
                  "AA reprojects depth alone",
                  width, height);
    core::log_message(core::LogLevel::Warning, "renderer", message);
    return false;
  }
  target.width = width;
  target.height = height;
  return true;
}

/// Whether the pass draws `command`: an opaque draw render prep saw move,
/// unless the pass cannot replay where the scene drew it (foliage sway).
bool draws_velocity(const DrawCommand &command) noexcept {
  return ((command.passMask & kPassVelocity) != 0U) &&
         (command.foliageWindStrength == 0.0F);
}

/// The program `command` draws through: skinned when it is posed, MASKED
/// when `mask` is a texture.
const VelocityProgram &program_for(const VelocityPassResources &pass,
                                   bool posed,
                                   DeviceTextureHandle mask) noexcept {
  if (mask != kInvalidDeviceTexture) {
    return posed ? pass.skinnedMasked : pass.rigidMasked;
  }
  return posed ? pass.skinned : pass.rigid;
}

/// Uploads the opacity mask, cutoff and UV transform a bound MASKED
/// program discards by.
void upload_mask(const RenderDevice *dev, const VelocityProgram &program,
                 const Material &material, DeviceTextureHandle mask) noexcept {
  dev->bind_texture_slot(kMaskUnit, mask);
  dev->set_param_i32(program.mask, static_cast<int>(kMaskUnit));
  dev->set_param_f32(program.alphaCutoff, material.alphaCutoff);
  dev->set_param_vec2(program.uvTiling, &material.uvTiling.x);
  dev->set_param_vec2(program.uvOffset, &material.uvOffset.x);
}

/// Binds the program `command` draws through, with its palette when it is
/// posed and its mask when it is MASKED; null when there is none or the
/// palette will not upload.
const VelocityProgram *bind_program_for(VelocityPassResources &pass,
                                        const RenderDevice *dev,
                                        const GpuMesh &mesh,
                                        const DrawCommand &command,
                                        DeviceProgramHandle *bound) noexcept {
  const bool posed =
      mesh.hasSkin && (command.skinPalette != kInvalidSkinPalette);
  const DeviceTextureHandle mask = alpha_mask_texture(command.material);
  const VelocityProgram &program = program_for(pass, posed, mask);
  if (program.program == kInvalidDeviceProgram) {
    return nullptr;
  }
  if (*bound != program.program) {
    dev->bind_program(program.program);
    *bound = program.program;
  }
  if (posed && !upload_bone_palette(dev, command.skinPalette, program.bones,
                                    &pass.lastBonePalette)) {
    return nullptr;
  }
  if (mask != kInvalidDeviceTexture) {
    upload_mask(dev, program, command.material, mask);
  }
  return &program;
}

void draw_moved(const RenderDevice *dev, const VelocityProgram &program,
                const VelocityFrame &frame, const GpuMesh &mesh,
                const DrawCommand &command) noexcept {
  const math::Mat4 current =
      math::mul(frame.currentViewProjection, command.modelMatrix);
  const math::Mat4 previous =
      math::mul(frame.previousViewProjection, command.previousModelMatrix);
  dev->set_param_mat4(program.model, &command.modelMatrix.columns[0].x);
  dev->set_param_mat4(program.view, &frame.view.columns[0].x);
  dev->set_param_mat4(program.projection, &frame.projection.columns[0].x);
  dev->set_param_mat4(program.current, &current.columns[0].x);
  dev->set_param_mat4(program.previous, &previous.columns[0].x);
  dev->set_param_mat4(program.inverseProjection,
                      &frame.inverseProjection.columns[0].x);
  dev->set_param_vec4(program.texel, frame.texel);
  dev->set_param_i32(program.depthSampler, static_cast<int>(kDepthUnit));
  static_cast<void>(draw_mesh_section(dev, mesh, command.section));
}

VelocityFrame velocity_frame(const FrameFlushContext &ctx,
                             const math::Mat4 &previousViewProjection) noexcept {
  VelocityFrame frame{};
  frame.view = ctx.viewMat;
  frame.projection = ctx.projMat;
  frame.currentViewProjection = ctx.unjitteredViewProjection;
  frame.previousViewProjection = previousViewProjection;
  if (!math::inverse(ctx.projMat, &frame.inverseProjection)) {
    frame.inverseProjection = math::Mat4{};
  }
  frame.texel[0] = 1.0F / static_cast<float>(ctx.drawableWidth);
  frame.texel[1] = 1.0F / static_cast<float>(ctx.drawableHeight);
  return frame;
}

/// Draws every moved opaque draw of the view; returns how many.
std::size_t draw_moved_draws(FrameFlushContext &ctx,
                             VelocityPassResources &pass,
                             const VelocityFrame &frame) noexcept {
  pass.lastBonePalette = kNoPalette;
  DeviceProgramHandle bound = kInvalidDeviceProgram;
  std::size_t drawn = 0U;
  for (std::size_t i = 0U; i < ctx.opaqueCount; ++i) {
    const DrawCommand &command = ctx.commandBufferView.data[i];
    const GpuMesh *mesh = draws_velocity(command)
                              ? lookup_gpu_mesh(ctx.registry, command.mesh)
                              : nullptr;
    if ((mesh == nullptr) || (mesh->geometry == kInvalidDeviceGeometry) ||
        (mesh->vertexCount == 0U)) {
      continue;
    }
    const VelocityProgram *program =
        bind_program_for(pass, ctx.dev, *mesh, command, &bound);
    if (program != nullptr) {
      draw_moved(ctx.dev, *program, frame, *mesh, command);
      ++drawn;
    }
  }
  return drawn;
}

/// Clears `target` and draws the view's moved draws into it.
void draw_velocity(FrameFlushContext &ctx, VelocityPassResources &pass,
                   const VelocityViewTarget &target,
                   const math::Mat4 &previousViewProjection) noexcept {
  const RenderDevice *dev = ctx.dev;
  bind_pass_target(dev, target.target,
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   kVelocityClear,
                   RenderState{DepthTest::Disabled, false, BlendMode::Disabled,
                               CullMode::Back});
  dev->bind_texture_slot(kDepthUnit,
                         pass_resource_texture(current_scene_depth(ctx)));
  ctx.frameStats.drawCalls += static_cast<std::uint32_t>(
      draw_moved_draws(ctx, pass, velocity_frame(ctx, previousViewProjection)));
  dev->bind_texture_slot(kDepthUnit, kInvalidDeviceTexture);
  dev->bind_texture_slot(kMaskUnit, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
}

} // namespace

ViewMotion flush_velocity_pass(FrameFlushContext &ctx,
                               VelocityPassResources &pass,
                               VelocityViewTarget &target,
                               bool wanted) noexcept {
  ViewMotion motion{};
  motion.measured = target.hasPrevious;
  // Read before ensure_target, which starts a recreated target afresh.
  const math::Mat4 previousViewProjection = target.previousViewProjection;
  math::Mat4 inverse{};
  if (motion.measured &&
      math::inverse(ctx.unjitteredViewProjection, &inverse)) {
    motion.reprojection = math::mul(previousViewProjection, inverse);
  }
  if (wanted && motion.measured && pass.available &&
      ensure_target(target, ctx.dev, ctx.drawableWidth, ctx.drawableHeight)) {
    draw_velocity(ctx, pass, target, previousViewProjection);
    motion.velocity = target.texture;
  }
  target.previousViewProjection = ctx.unjitteredViewProjection;
  target.hasPrevious = true;
  return motion;
}

} // namespace engine::renderer

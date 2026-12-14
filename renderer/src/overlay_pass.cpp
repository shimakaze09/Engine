// Implements the overlay pass's flush declared in overlay_pass.h.

#include "overlay_pass.h"
#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "mesh_draw.h"

#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

namespace {

/// The sampler unit the albedo map is read from.
constexpr std::uint32_t kAlbedoUnit = 0U;

/// Binds the target holding the view's finished image: the scene colour
/// once FXAA drew it there, else the final target the tonemap wrote.
void bind_finished_image(const FrameFlushContext &ctx) noexcept {
  const bool fxaa = ctx.backend.view().fxaaApplied;
  const PassResourceId image =
      fxaa ? ctx.passRes.sceneColor : ctx.passRes.finalColor;
  bind_pass_target(
      ctx.dev, pass_resource_target(image),
      {0, 0, ctx.drawableWidth, ctx.drawableHeight},
      with_formats(kDrawOver, fxaa ? kSceneFormats : kFinalColorFormats),
      RenderState{DepthTest::Disabled, false, BlendMode::Alpha,
                  CullMode::Back});
}

/// Draws `command`'s section of `mesh` in its authored colour.
void draw_overlay(const FrameFlushContext &ctx,
                  const OverlayPassResources &pass, const GpuMesh &mesh,
                  const DrawCommand &command) noexcept {
  const RenderDevice *dev = ctx.dev;
  const Material &material = command.material;
  const math::Mat4 mvp =
      math::mul(ctx.unjitteredViewProjection, command.modelMatrix);
  const DeviceTextureHandle albedo =
      texture_device_handle(material.albedoTexture);
  const bool textured = albedo != kInvalidDeviceTexture;
  const float color[4] = {material.albedo.x, material.albedo.y,
                          material.albedo.z, material.opacity};
  const float emissive[4] = {material.emissive.x, material.emissive.y,
                             material.emissive.z, textured ? 1.0F : 0.0F};
  dev->set_param_mat4(pass.modelViewProjection, &mvp.columns[0].x);
  dev->set_param_vec4(pass.color, color);
  dev->set_param_vec4(pass.emissive, emissive);
  dev->bind_texture_slot(kAlbedoUnit,
                         textured ? albedo : ctx.backend.fallbackTexture2D);
  dev->set_param_i32(pass.albedoMap, static_cast<int>(kAlbedoUnit));
  static_cast<void>(draw_mesh_section(dev, mesh, command.section));
}

} // namespace

std::uint32_t flush_overlay_pass(FrameFlushContext &ctx,
                                 const OverlayPassResources &pass) noexcept {
  const CommandBufferView &list = ctx.auxiliaryView;
  if (!pass.available || (list.data == nullptr)) {
    return 0U;
  }
  std::uint32_t drawn = 0U;
  for (std::uint32_t i = 0U; i < list.count; ++i) {
    const DrawCommand &command = list.data[i];
    const GpuMesh *mesh = ((command.passMask & kPassOverlay) != 0U)
                              ? lookup_gpu_mesh(ctx.registry, command.mesh)
                              : nullptr;
    if ((mesh == nullptr) || (mesh->geometry == kInvalidDeviceGeometry)) {
      continue;
    }
    if (drawn == 0U) {
      bind_finished_image(ctx);
      ctx.dev->bind_program(pass.program);
    }
    draw_overlay(ctx, pass, *mesh, command);
    ++drawn;
  }
  if (drawn != 0U) {
    ctx.dev->bind_texture_slot(kAlbedoUnit, kInvalidDeviceTexture);
    ctx.dev->bind_program(kInvalidDeviceProgram);
  }
  return drawn;
}

} // namespace engine::renderer

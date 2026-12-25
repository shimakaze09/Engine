// Implements the decal pass declared in decal_pass.h: one draw of the
// unit box per decal into the G-buffer's albedo, whose fragment stage
// (decal.fs.sc) finds the surface behind each pixel from the G-buffer's
// depth and layers.

#include "decal_pass.h"
#include "front_face.h"
#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/texture_loader.h"

#include <cstddef>
#include <cstdint>

namespace engine::renderer {

namespace {

/// The unit box's corners, x slowest, and its triangles, wound
/// counter-clockwise seen from outside, in the device's 32-bit indices.
constexpr float kBoxCorners[24] = {-0.5F, -0.5F, -0.5F, -0.5F, -0.5F, 0.5F,
                                   -0.5F, 0.5F,  -0.5F, -0.5F, 0.5F,  0.5F,
                                   0.5F,  -0.5F, -0.5F, 0.5F,  -0.5F, 0.5F,
                                   0.5F,  0.5F,  -0.5F, 0.5F,  0.5F,  0.5F};
constexpr std::uint32_t kBoxIndices[36] = {
    0U, 1U, 3U, 0U, 3U, 2U, 4U, 6U, 7U, 4U, 7U, 5U, 0U, 4U, 5U, 0U, 5U, 1U,
    2U, 3U, 7U, 2U, 7U, 6U, 0U, 2U, 6U, 0U, 6U, 4U, 1U, 5U, 7U, 1U, 7U, 3U};
constexpr std::int32_t kBoxIndexCount = 36;
/// Sampler units: the G-buffer's depth, its layers, the decal's texture.
constexpr std::uint32_t kDepthUnit = 0U;
constexpr std::uint32_t kLayersUnit = 1U;
constexpr std::uint32_t kTextureUnit = 2U;

bool create_box(DecalPassResources &pass, const RenderDevice *dev) noexcept {
  BufferDesc vertices{};
  vertices.sizeBytes = static_cast<std::ptrdiff_t>(sizeof(kBoxCorners));
  vertices.data = kBoxCorners;
  pass.boxVertices = dev->create_buffer(vertices);
  BufferDesc indices{};
  indices.usage = BufferUsage::Index;
  indices.sizeBytes = static_cast<std::ptrdiff_t>(sizeof(kBoxIndices));
  indices.data = kBoxIndices;
  pass.boxIndices = dev->create_buffer(indices);
  GeometryDesc box{};
  box.vertexBuffer = pass.boxVertices;
  box.indexBuffer = pass.boxIndices;
  box.layout.strideBytes = static_cast<std::int32_t>(sizeof(float) * 3U);
  box.layout.attributeCount = 1U;
  box.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  pass.box = ((pass.boxVertices != kInvalidDeviceBuffer) &&
              (pass.boxIndices != kInvalidDeviceBuffer))
                 ? dev->create_geometry(box)
                 : kInvalidDeviceGeometry;
  return pass.box != kInvalidDeviceGeometry;
}

bool resolve_decal_program(DecalPassResources &pass,
                           const RenderDevice *dev) noexcept {
  pass.program = shader_device_program(pass.shader);
  if (pass.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  const DeviceProgramHandle p = pass.program;
  pass.viewProjection = required_param(&ok, dev, p, "uDecalViewProjection");
  pass.boxToWorld = required_param(&ok, dev, p, "uDecalBoxToWorld");
  pass.invViewProjection =
      required_param(&ok, dev, p, "uDecalInvViewProjection");
  pass.worldToBox = required_param(&ok, dev, p, "uDecalWorldToBox");
  pass.color = required_param(&ok, dev, p, "uDecalColor");
  pass.params = required_param(&ok, dev, p, "uDecalParams");
  pass.depthSampler = required_param(&ok, dev, p, "sDecalDepth");
  pass.layersSampler = required_param(&ok, dev, p, "sDecalLayers");
  pass.textureSampler = required_param(&ok, dev, p, "sDecalTexture");
  return ok;
}

/// Binds the albedo target, the program and what every decal shares: the
/// camera both ways, and the G-buffer's depth and layers. False, binding
/// nothing, when the camera has no inverse to rebuild positions with.
bool bind_pass(const FrameFlushContext &ctx,
               const DecalPassResources &pass) noexcept {
  math::Mat4 invViewProjection{};
  if (!math::inverse(ctx.viewProjection, &invViewProjection)) {
    return false;
  }
  const RenderDevice *dev = ctx.dev;
  bind_pass_target(dev, pass_resource_target(ctx.passRes.gbufferDecals),
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   with_formats(kDrawOver, kGBufferAlbedoFormats),
                   RenderState{DepthTest::Disabled, false,
                               BlendMode::AlphaColorOnly, CullMode::Front});
  dev->bind_program(pass.program);
  dev->set_param_mat4(pass.viewProjection, &ctx.viewProjection.columns[0].x);
  dev->set_param_mat4(pass.invViewProjection, &invViewProjection.columns[0].x);
  dev->set_param_i32(pass.depthSampler, static_cast<std::int32_t>(kDepthUnit));
  dev->set_param_i32(pass.layersSampler,
                     static_cast<std::int32_t>(kLayersUnit));
  dev->set_param_i32(pass.textureSampler,
                     static_cast<std::int32_t>(kTextureUnit));
  dev->bind_texture_slot(kDepthUnit,
                         pass_resource_texture(ctx.passRes.gbufferDepth));
  dev->bind_texture_slot(kLayersUnit,
                         pass_resource_texture(ctx.passRes.gbufferLayers));
  return true;
}

/// Draws one decal. A decal without a texture binds the fallback, which
/// WebGL needs rather than nothing.
void draw_decal(FrameFlushContext &ctx, const DecalPassResources &pass,
                const DecalDraw &decal) noexcept {
  const RenderDevice *dev = ctx.dev;
  const DeviceTextureHandle texture = texture_device_handle(decal.texture);
  const bool textured = (decal.texture != kInvalidTextureHandle) &&
                        (texture != kInvalidDeviceTexture);
  dev->bind_texture_slot(kTextureUnit,
                         textured ? texture : ctx.backend.fallbackTexture2D);
  dev->set_param_mat4(pass.boxToWorld, &decal.boxToWorld.columns[0].x);
  dev->set_param_mat4(pass.worldToBox, &decal.worldToBox.columns[0].x);
  dev->set_param_vec4(pass.color, &decal.color.x);
  // The layers cross as two 16-bit halves, which a float holds exactly
  // (render_layers.sh).
  const float params[4] = {static_cast<float>(decal.layers & 0xFFFFU),
                           static_cast<float>(decal.layers >> 16U),
                           textured ? 1.0F : 0.0F, 0.0F};
  dev->set_param_vec4(pass.params, params);
  const FrontFaceScope frontFace(dev, math::mirrors(decal.boxToWorld));
  dev->draw_indexed(pass.box, 0, kBoxIndexCount);
  ++ctx.frameStats.drawCalls;
  ++ctx.frameStats.decalDraws;
  ctx.frameStats.triangleCount +=
      static_cast<std::uint64_t>(kBoxIndexCount / 3);
}

} // namespace

bool init_decal_pass(DecalPassResources &pass,
                     const RenderDevice *dev) noexcept {
  if (dev == nullptr) {
    return false;
  }
  pass.shader = load_configured_shader_program("decal.vert", "decal.frag");
  pass.available = (pass.shader != kInvalidShaderProgram) &&
                   resolve_decal_program(pass, dev) && create_box(pass, dev);
  if (!pass.available) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "decal pass: its program or box is unavailable; "
                      "decals are not drawn");
  }
  return pass.available;
}

bool resolve_decal_pass(DecalPassResources &pass,
                        const RenderDevice *dev) noexcept {
  pass.available = (pass.shader != kInvalidShaderProgram) &&
                   resolve_decal_program(pass, dev) &&
                   (pass.box != kInvalidDeviceGeometry);
  return pass.available;
}

void release_decal_pass(DecalPassResources &pass,
                        const RenderDevice *dev) noexcept {
  if (dev != nullptr) {
    dev->destroy_geometry(pass.box);
    dev->destroy_buffer(pass.boxVertices);
    dev->destroy_buffer(pass.boxIndices);
  }
  if (pass.shader != kInvalidShaderProgram) {
    destroy_shader_program(pass.shader);
  }
  pass = DecalPassResources{};
}

bool decal_list_draws(const DecalDrawList *list) noexcept {
  return (list != nullptr) && (list->decals != nullptr) && (list->count > 0U);
}

void flush_decal_pass(FrameFlushContext &ctx, DecalPassResources &pass,
                      const DecalDrawList &list) noexcept {
  if (!pass.available || !decal_list_draws(&list)) {
    return;
  }
  gpu_profiler_begin_pass(GpuPassId::Decals);
  if (bind_pass(ctx, pass)) {
    for (std::size_t i = 0U; i < list.count; ++i) {
      draw_decal(ctx, pass, list.decals[i]);
    }
  }
  gpu_profiler_end_pass(GpuPassId::Decals);
  // The profiler answers for the last frame it resolved, as every pass's
  // timing does.
  ctx.frameStats.gpuDecalMs = gpu_profiler_pass_ms(GpuPassId::Decals);
  const RenderDevice *dev = ctx.dev;
  dev->bind_texture_slot(kDepthUnit, kInvalidDeviceTexture);
  dev->bind_texture_slot(kLayersUnit, kInvalidDeviceTexture);
  dev->bind_texture_slot(kTextureUnit, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
}

} // namespace engine::renderer

// Implements the particle pass declared in particle_pass.h: instanced
// camera-facing quads, one draw per batch (or per kMaxParticlesPerDraw of
// a larger one), with the batch's blend, texture, sheet and softness.

#include "particle_pass.h"
#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"
#include "engine/math/mat4.h"
#include "engine/renderer/texture_loader.h"

#include <algorithm>
#include <cstddef>
#include <new>

namespace engine::renderer {

namespace {

/// The quad's corners, as positions in [-0.5, 0.5] on the view plane.
constexpr float kQuadCorners[12] = {-0.5F, -0.5F, 0.0F, 0.5F,  -0.5F, 0.0F,
                                    0.5F,  0.5F,  0.0F, -0.5F, 0.5F,  0.0F};
constexpr std::uint32_t kQuadIndices[6] = {0U, 1U, 2U, 0U, 2U, 3U};
/// Sampler units: the batch texture, then the scene depth.
constexpr std::uint32_t kTextureUnit = 0U;
constexpr std::uint32_t kDepthUnit = 1U;

/// The camera vectors the billboards face and the soft-particle depth
/// compares along, from the view matrix's rows.
struct ParticleCamera final {
  float right[4] = {};
  float up[4] = {};
  float eye[4] = {};
  float forward[4] = {};
};

ParticleCamera particle_camera(const FrameFlushContext &ctx) noexcept {
  const math::Mat4 &v = ctx.viewMat;
  ParticleCamera camera{};
  const float right[4] = {v.columns[0].x, v.columns[1].x, v.columns[2].x, 0.0F};
  const float up[4] = {v.columns[0].y, v.columns[1].y, v.columns[2].y, 0.0F};
  const float forward[4] = {-v.columns[0].z, -v.columns[1].z, -v.columns[2].z,
                            0.0F};
  const math::Vec3 &position = ctx.backend.view().camera.position;
  const float eye[4] = {position.x, position.y, position.z, 0.0F};
  std::copy(right, right + 4, camera.right);
  std::copy(up, up + 4, camera.up);
  std::copy(forward, forward + 4, camera.forward);
  std::copy(eye, eye + 4, camera.eye);
  return camera;
}

/// The eye depth of `position` along the camera's forward. NaN reads as 0:
/// std::sort needs a strict weak order, which a NaN key breaks.
float eye_depth(const ParticleCamera &camera,
                const math::Vec4 &position) noexcept {
  const float depth = ((position.x - camera.eye[0]) * camera.forward[0]) +
                      ((position.y - camera.eye[1]) * camera.forward[1]) +
                      ((position.z - camera.eye[2]) * camera.forward[2]);
  return (depth == depth) ? depth : 0.0F;
}

VertexLayout instance_layout() noexcept {
  VertexLayout layout{};
  layout.strideBytes = static_cast<std::int32_t>(sizeof(ParticleInstance));
  layout.attributeCount = 3U;
  layout.attributes[0] = {VertexSemantic::InstanceModel0, 4,
                          static_cast<std::int32_t>(
                              offsetof(ParticleInstance, positionSize))};
  layout.attributes[1] = {
      VertexSemantic::InstanceModel1, 4,
      static_cast<std::int32_t>(offsetof(ParticleInstance, color))};
  layout.attributes[2] = {VertexSemantic::InstanceModel2, 4,
                          static_cast<std::int32_t>(
                              offsetof(ParticleInstance, rotationFrame))};
  return layout;
}

bool create_pass_geometry(ParticlePassResources &pass,
                          const RenderDevice *dev) noexcept {
  BufferDesc vertices{};
  vertices.sizeBytes = static_cast<std::ptrdiff_t>(sizeof(kQuadCorners));
  vertices.data = kQuadCorners;
  pass.quadVertices = dev->create_buffer(vertices);
  BufferDesc indices{};
  indices.usage = BufferUsage::Index;
  indices.sizeBytes = static_cast<std::ptrdiff_t>(sizeof(kQuadIndices));
  indices.data = kQuadIndices;
  pass.quadIndices = dev->create_buffer(indices);
  BufferDesc instances{};
  instances.access = BufferAccess::Stream;
  pass.instances = dev->create_buffer(instances);
  GeometryDesc quad{};
  quad.vertexBuffer = pass.quadVertices;
  quad.indexBuffer = pass.quadIndices;
  quad.layout.strideBytes = static_cast<std::int32_t>(sizeof(float) * 3U);
  quad.layout.attributeCount = 1U;
  quad.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  pass.quad = ((pass.quadVertices != kInvalidDeviceBuffer) &&
               (pass.quadIndices != kInvalidDeviceBuffer) &&
               (pass.instances != kInvalidDeviceBuffer))
                  ? dev->create_geometry(quad)
                  : kInvalidDeviceGeometry;
  return pass.quad != kInvalidDeviceGeometry;
}

bool allocate_scratch(ParticlePassResources &pass) noexcept {
  pass.scratch = new (std::nothrow) ParticleInstance[kMaxParticlesPerDraw];
  pass.order = new (std::nothrow) std::uint32_t[kMaxParticlesPerDraw];
  pass.keys = new (std::nothrow) float[kMaxParticlesPerDraw];
  pass.batchOrder = new (std::nothrow) std::uint32_t[kMaxParticleBatches];
  pass.batchKeys = new (std::nothrow) float[kMaxParticleBatches];
  return (pass.scratch != nullptr) && (pass.order != nullptr) &&
         (pass.keys != nullptr) && (pass.batchOrder != nullptr) &&
         (pass.batchKeys != nullptr);
}

/// Orders `count` indices by `keys`, larger first, ties by index, so the
/// order is the same on every platform. std::sort allocates nothing.
void sort_far_to_near(std::uint32_t *order, const float *keys,
                      std::uint32_t count) noexcept {
  for (std::uint32_t i = 0U; i < count; ++i) {
    order[i] = i;
  }
  std::sort(order, order + count, [keys](std::uint32_t a, std::uint32_t b) {
    if (keys[a] != keys[b]) {
      return keys[a] > keys[b];
    }
    return a < b;
  });
}

/// Binds the batch's blend, texture, sheet and softness.
void bind_batch(const ParticlePassResources &pass, const RenderDevice *dev,
                const ParticleBatch &batch,
                DeviceTextureHandle sceneDepth) noexcept {
  dev->apply_render_state(
      RenderState{DepthTest::Less, false,
                  (batch.blend == ParticleBlendMode::Additive)
                      ? BlendMode::Additive
                      : BlendMode::Alpha,
                  CullMode::None});
  const DeviceTextureHandle texture = texture_device_handle(batch.texture);
  dev->bind_texture_slot(kTextureUnit, texture);
  const float textureFlag[4] = {
      (texture != kInvalidDeviceTexture) ? 1.0F : 0.0F, 0.0F, 0.0F, 0.0F};
  dev->set_param_vec4(pass.textureFlag, textureFlag);
  const float batchParams[4] = {
      batch.softness, (sceneDepth != kInvalidDeviceTexture) ? 1.0F : 0.0F,
      static_cast<float>(batch.sheetColumns),
      static_cast<float>(batch.sheetRows)};
  dev->set_param_vec4(pass.batch, batchParams);
}

/// Draws the `count` instances at `source`, far to near when `sorted`.
void draw_chunk(const ParticlePassResources &pass, const RenderDevice *dev,
                const ParticleCamera &camera, const ParticleInstance *source,
                std::uint32_t count, bool sorted) noexcept {
  if (sorted) {
    for (std::uint32_t i = 0U; i < count; ++i) {
      pass.keys[i] = eye_depth(camera, source[i].positionSize);
    }
    sort_far_to_near(pass.order, pass.keys, count);
  }
  for (std::uint32_t i = 0U; i < count; ++i) {
    pass.scratch[i] = source[sorted ? pass.order[i] : i];
  }
  dev->update_buffer(pass.instances, pass.scratch,
                     static_cast<std::ptrdiff_t>(count *
                                                 sizeof(ParticleInstance)));
  if (dev->set_geometry_instance_stream(pass.quad, pass.instances,
                                        instance_layout())) {
    dev->draw_indexed_instanced(pass.quad, 0, 6,
                                static_cast<std::int32_t>(count));
  }
}

/// Binds the program and every parameter the batches share.
void bind_pass(const FrameFlushContext &ctx, const ParticlePassResources &pass,
               const ParticleCamera &camera,
               DeviceTextureHandle sceneDepth) noexcept {
  const RenderDevice *dev = ctx.dev;
  bind_pass_target(dev, pass_resource_target(ctx.passRes.sceneColor),
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   with_formats(kDrawOver, kSceneFormats));
  dev->bind_program(pass.program);
  dev->set_param_mat4(pass.viewProjection, &ctx.viewProjection.columns[0].x);
  dev->set_param_vec4(pass.right, camera.right);
  dev->set_param_vec4(pass.up, camera.up);
  dev->set_param_vec4(pass.eye, camera.eye);
  dev->set_param_vec4(pass.forward, camera.forward);
  const float depth[4] = {
      ctx.nearP, ctx.farP, dev->caps.depthZeroToOne ? 1.0F : 0.0F,
      math::projection_is_orthographic(ctx.backend.view().camera.projection)
          ? 1.0F
          : 0.0F};
  dev->set_param_vec4(pass.depth, depth);
  dev->set_param_i32(pass.textureSampler, static_cast<std::int32_t>(kTextureUnit));
  dev->set_param_i32(pass.depthSampler, static_cast<std::int32_t>(kDepthUnit));
  dev->bind_texture_slot(kDepthUnit, sceneDepth);
}

/// How many of `list`'s batches draw, reporting once when it overflows.
std::uint32_t drawn_batch_count(ParticlePassResources &pass,
                                const ParticleDrawList &list) noexcept {
  if ((list.batchCount > kMaxParticleBatches) && !pass.overflowReported) {
    pass.overflowReported = true;
    core::log_message(core::LogLevel::Warning, "renderer",
                      "particle pass: more batches than it draws; the rest "
                      "of the list is dropped");
  }
  return static_cast<std::uint32_t>(
      std::min(list.batchCount, kMaxParticleBatches));
}

bool batch_in_list(const ParticleDrawList &list,
                   const ParticleBatch &batch) noexcept {
  return (batch.instanceCount > 0U) &&
         (batch.firstInstance <= list.instanceCount) &&
         (batch.instanceCount <= (list.instanceCount - batch.firstInstance));
}

bool particle_pass_resources_ready(const ParticlePassResources &pass) noexcept {
  return (pass.quad != kInvalidDeviceGeometry) && (pass.scratch != nullptr) &&
         (pass.order != nullptr) && (pass.keys != nullptr) &&
         (pass.batchOrder != nullptr) && (pass.batchKeys != nullptr);
}

bool resolve_particle_pass_program(ParticlePassResources &pass,
                                   const RenderDevice *dev) noexcept {
  pass.program = shader_device_program(pass.shader);
  if (pass.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  const DeviceProgramHandle p = pass.program;
  pass.viewProjection = required_param(&ok, dev, p, "uViewProjection");
  pass.right = required_param(&ok, dev, p, "uParticleRight");
  pass.up = required_param(&ok, dev, p, "uParticleUp");
  pass.eye = required_param(&ok, dev, p, "uParticleEye");
  pass.forward = required_param(&ok, dev, p, "uParticleForward");
  pass.batch = required_param(&ok, dev, p, "uParticleBatch");
  pass.depth = required_param(&ok, dev, p, "uParticleDepth");
  pass.textureFlag = required_param(&ok, dev, p, "uParticleTexture");
  pass.textureSampler = required_param(&ok, dev, p, "sParticleTexture");
  pass.depthSampler = required_param(&ok, dev, p, "sParticleSceneDepth");
  return ok;
}

} // namespace

bool init_particle_pass(ParticlePassResources &pass,
                        const RenderDevice *dev) noexcept {
  if ((dev == nullptr) || !dev->caps.instancing) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "particle pass: the device has no instancing; "
                      "particles are not drawn");
    return false;
  }
  pass.shader =
      load_configured_shader_program("particle.vert", "particle.frag");
  pass.available = (pass.shader != kInvalidShaderProgram) &&
                   resolve_particle_pass_program(pass, dev) &&
                   create_pass_geometry(pass, dev) && allocate_scratch(pass);
  if (!pass.available) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "particle pass: its program, geometry or scratch is "
                      "unavailable; particles are not drawn");
  }
  return pass.available;
}

bool resolve_particle_pass(ParticlePassResources &pass,
                           const RenderDevice *dev) noexcept {
  pass.available = (pass.shader != kInvalidShaderProgram) &&
                   resolve_particle_pass_program(pass, dev) &&
                   particle_pass_resources_ready(pass);
  return pass.available;
}

void release_particle_pass(ParticlePassResources &pass,
                           const RenderDevice *dev) noexcept {
  if (dev != nullptr) {
    dev->destroy_geometry(pass.quad);
    dev->destroy_buffer(pass.quadVertices);
    dev->destroy_buffer(pass.quadIndices);
    dev->destroy_buffer(pass.instances);
  }
  if (pass.shader != kInvalidShaderProgram) {
    destroy_shader_program(pass.shader);
  }
  delete[] pass.scratch;
  delete[] pass.order;
  delete[] pass.keys;
  delete[] pass.batchOrder;
  delete[] pass.batchKeys;
  pass = ParticlePassResources{};
}

void flush_particle_pass(FrameFlushContext &ctx, ParticlePassResources &pass,
                         const ParticleDrawList *list, bool deferred) noexcept {
  if (!pass.available || (list == nullptr) || (list->batchCount == 0U) ||
      (list->batches == nullptr) || (list->instances == nullptr)) {
    return;
  }
  const DeviceTextureHandle sceneDepth =
      deferred ? pass_resource_texture(ctx.passRes.gbufferDepth)
               : kInvalidDeviceTexture;
  const ParticleCamera camera = particle_camera(ctx);
  const std::uint32_t batchCount = drawn_batch_count(pass, *list);
  for (std::uint32_t i = 0U; i < batchCount; ++i) {
    pass.batchKeys[i] = eye_depth(
        camera, math::Vec4(list->batches[i].center.x, list->batches[i].center.y,
                           list->batches[i].center.z, 0.0F));
  }
  sort_far_to_near(pass.batchOrder, pass.batchKeys, batchCount);
  bind_pass(ctx, pass, camera, sceneDepth);
  for (std::uint32_t i = 0U; i < batchCount; ++i) {
    const ParticleBatch &batch = list->batches[pass.batchOrder[i]];
    if (!batch_in_list(*list, batch)) {
      continue;
    }
    bind_batch(pass, ctx.dev, batch, sceneDepth);
    const bool sorted = (batch.blend == ParticleBlendMode::Alpha);
    for (std::uint32_t done = 0U; done < batch.instanceCount;
         done += kMaxParticlesPerDraw) {
      draw_chunk(pass, ctx.dev, camera,
                 list->instances + batch.firstInstance + done,
                 std::min(batch.instanceCount - done, kMaxParticlesPerDraw),
                 sorted);
    }
  }
  ctx.dev->bind_texture_slot(kTextureUnit, kInvalidDeviceTexture);
  ctx.dev->bind_texture_slot(kDepthUnit, kInvalidDeviceTexture);
}

} // namespace engine::renderer

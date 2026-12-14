// Implements GPU instance culling declared in instance_cull.h.

#include "instance_cull.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

namespace engine::renderer {

namespace {

/// Storage units the dispatch reads the instances from and writes the
/// arguments to, as instance_cull.cs.sc declares them.
constexpr std::uint32_t kInstancesUnit = 0U;
constexpr std::uint32_t kArgumentsUnit = 1U;

/// Instances one thread group culls (the shader's NUM_THREADS).
constexpr std::uint32_t kGroupSize = 64U;

bool fits_uniform(const InstanceCullDraw &draw) noexcept {
  return (draw.instanceCount != 0U) &&
         (draw.instanceCount <= kMaxInstanceCullValue) &&
         (draw.section.indexCount <= kMaxInstanceCullValue) &&
         (draw.section.firstIndex <= kMaxInstanceCullValue);
}

} // namespace

bool resolve_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *dev) noexcept {
  cull.available = false;
  cull.program = shader_device_program(cull.shader);
  if ((cull.program == kInvalidDeviceProgram) || !dev->caps.drawIndirect) {
    return false;
  }
  bool ok = true;
  cull.planes = required_param(&ok, dev, cull.program, "u_cullPlanes");
  cull.center = required_param(&ok, dev, cull.program, "u_cullCenter");
  cull.extents = required_param(&ok, dev, cull.program, "u_cullExtents");
  cull.draw = required_param(&ok, dev, cull.program, "u_cullDraw");
  cull.available = ok;
  return ok;
}

bool init_instance_cull(InstanceCullProgram &cull,
                        const RenderDevice *dev) noexcept {
  if (dev->caps.drawIndirect) {
    cull.shader = load_configured_compute_program("instance_cull.comp");
  }
  if (!resolve_instance_cull(cull, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "instance culling: no indirect draws or its program "
                      "is unavailable; GPU instance sets are not drawn");
  }
  return cull.available;
}

void release_instance_cull(InstanceCullProgram &cull,
                           const RenderDevice *) noexcept {
  if (cull.shader != kInvalidShaderProgram) {
    destroy_shader_program(cull.shader);
  }
  cull = InstanceCullProgram{};
}

bool record_instance_cull(const RenderDevice *dev,
                          const InstanceCullProgram &cull,
                          const InstanceCullDraw &draw,
                          const math::Frustum &frustum) noexcept {
  if (!cull.available || !fits_uniform(draw)) {
    return false;
  }
  float planes[6 * 4] = {};
  for (std::uint32_t p = 0U; p < 6U; ++p) {
    const math::Plane &plane = frustum.planes[p];
    planes[(p * 4U) + 0U] = plane.normal.x;
    planes[(p * 4U) + 1U] = plane.normal.y;
    planes[(p * 4U) + 2U] = plane.normal.z;
    planes[(p * 4U) + 3U] = plane.d;
  }
  const math::Vec3 &c = draw.boundsCenter;
  const math::Vec3 &h = draw.boundsHalfExtents;
  const float center[4] = {c.x, c.y, c.z, 0.0F};
  const float extents[4] = {h.x, h.y, h.z, 0.0F};
  const float run[4] = {static_cast<float>(draw.section.indexCount),
                        static_cast<float>(draw.section.firstIndex), 0.0F,
                        static_cast<float>(draw.instanceCount)};
  dev->bind_program(cull.program);
  dev->set_param_vec4_array(cull.planes, planes, 6);
  dev->set_param_vec4(cull.center, center);
  dev->set_param_vec4(cull.extents, extents);
  dev->set_param_vec4(cull.draw, run);
  dev->bind_storage_buffer(kInstancesUnit, draw.instances, StorageAccess::Read);
  dev->bind_storage_buffer(kArgumentsUnit, draw.arguments,
                           StorageAccess::Write);
  dev->dispatch((draw.instanceCount + kGroupSize - 1U) / kGroupSize, 1U, 1U);
  dev->bind_storage_buffer(kInstancesUnit, kInvalidDeviceStorageBuffer,
                           StorageAccess::Read);
  dev->bind_storage_buffer(kArgumentsUnit, kInvalidDeviceStorageBuffer,
                           StorageAccess::Read);
  dev->bind_program(kInvalidDeviceProgram);
  return true;
}

void draw_culled_instances(const RenderDevice *dev,
                           DeviceGeometryHandle geometry,
                           const InstanceCullDraw &draw) noexcept {
  if (draw.instanceCount == 0U) {
    return;
  }
  dev->draw_instances_indirect(geometry, draw.instances, draw.arguments, 0U,
                               draw.instanceCount);
}

} // namespace engine::renderer

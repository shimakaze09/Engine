// Records the GPU instance culling dispatches and the indirect draws that
// read them, declared in instance_cull.h; the programs' lifecycle is in
// instance_cull.cpp.

#include "instance_cull.h"

namespace engine::renderer {

namespace {

/// Storage units the culling dispatch reads the instances from and appends
/// to the lists at, as instance_cull.cs.sc declares them; the list-to-draw
/// and clearing dispatches read the lists at the first and write the
/// draws at the second.
constexpr std::uint32_t kInstancesUnit = 0U;
constexpr std::uint32_t kWordsUnit = 1U;
constexpr std::uint32_t kListsUnit = 0U;
constexpr std::uint32_t kArgumentsUnit = 1U;

/// Units a listed draw's vertex stage reads the set and its lists at
/// (instance_list_fetch.sh).
constexpr std::uint32_t kListedInstancesUnit = 14U;
constexpr std::uint32_t kListedWordsUnit = 15U;

/// Instances one thread group culls, and counters one clears (the
/// shaders' NUM_THREADS).
constexpr std::uint32_t kGroupSize = 64U;

bool fits_uniform(const InstanceCullDraw &draw) noexcept {
  return (draw.instanceCount != 0U) && (draw.instanceCount <= draw.capacity) &&
         (draw.capacity <= kMaxInstanceCullValue) && (draw.view < draw.views) &&
         (draw.section.indexCount <= kMaxInstanceCullValue) &&
         (draw.section.firstIndex <= kMaxInstanceCullValue);
}

/// u_instanceList for `draw`'s view, as instance_list.sh reads it.
void list_param(const InstanceCullDraw &draw, float out[4]) noexcept {
  out[0] = static_cast<float>(draw.view);
  out[1] = static_cast<float>(draw.capacity);
  out[2] = static_cast<float>(instance_list_counter_words(draw.views));
  out[3] = 0.0F;
}

void unbind_units(const RenderDevice *dev, std::uint32_t first,
                  std::uint32_t second) noexcept {
  dev->bind_storage_buffer(first, kInvalidDeviceStorageBuffer,
                           StorageAccess::Read);
  dev->bind_storage_buffer(second, kInvalidDeviceStorageBuffer,
                           StorageAccess::Read);
}

/// The section's run, then the instance count, as instance_cull.cs.sc and
/// instance_list_args.cs.sc read u_cullDraw.
void run_param(const InstanceCullDraw &draw, float out[4]) noexcept {
  out[0] = static_cast<float>(draw.section.indexCount);
  out[1] = static_cast<float>(draw.section.firstIndex);
  out[2] = 0.0F;
  out[3] = static_cast<float>(draw.instanceCount);
}

void record_append(const RenderDevice *dev, const InstanceCullProgram &cull,
                   const InstanceCullDraw &draw,
                   const math::Frustum &frustum) noexcept {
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
  float run[4] = {};
  run_param(draw, run);
  float list[4] = {};
  list_param(draw, list);
  dev->bind_program(cull.program);
  dev->set_param_vec4_array(cull.planes, planes, 6);
  dev->set_param_vec4(cull.center, center);
  dev->set_param_vec4(cull.extents, extents);
  dev->set_param_vec4(cull.draw, run);
  dev->set_param_vec4(cull.list, list);
  dev->bind_storage_buffer(kInstancesUnit, draw.instances, StorageAccess::Read);
  dev->bind_storage_buffer(kWordsUnit, draw.words, StorageAccess::ReadWrite);
  dev->dispatch((draw.instanceCount + kGroupSize - 1U) / kGroupSize, 1U, 1U);
  unbind_units(dev, kInstancesUnit, kWordsUnit);
}

void record_args(const RenderDevice *dev, const InstanceCullProgram &cull,
                 const InstanceCullDraw &draw) noexcept {
  float run[4] = {};
  run_param(draw, run);
  float list[4] = {};
  list_param(draw, list);
  dev->bind_program(cull.argsProgram);
  dev->set_param_vec4(cull.argsDraw, run);
  dev->set_param_vec4(cull.argsList, list);
  dev->bind_storage_buffer(kListsUnit, draw.words, StorageAccess::ReadWrite);
  dev->bind_storage_buffer(kArgumentsUnit, draw.arguments,
                           StorageAccess::Write);
  dev->dispatch(1U, 1U, 1U);
  unbind_units(dev, kListsUnit, kArgumentsUnit);
}

} // namespace

bool record_instance_list_clear(const RenderDevice *dev,
                                const InstanceCullProgram &cull,
                                DeviceStorageBufferHandle words,
                                std::uint32_t views) noexcept {
  if (!cull.available || (views == 0U)) {
    return false;
  }
  const std::uint32_t counters = instance_list_counter_words(views);
  const float list[4] = {0.0F, 0.0F, static_cast<float>(counters), 0.0F};
  dev->bind_program(cull.clearProgram);
  dev->set_param_vec4(cull.clearList, list);
  dev->bind_storage_buffer(kListsUnit, words, StorageAccess::ReadWrite);
  dev->dispatch((counters + kGroupSize - 1U) / kGroupSize, 1U, 1U);
  dev->bind_storage_buffer(kListsUnit, kInvalidDeviceStorageBuffer,
                           StorageAccess::Read);
  dev->bind_program(kInvalidDeviceProgram);
  return true;
}

bool record_instance_cull(const RenderDevice *dev,
                          const InstanceCullProgram &cull,
                          const InstanceCullDraw &draw,
                          const math::Frustum &frustum) noexcept {
  if (!cull.available || !fits_uniform(draw)) {
    return false;
  }
  record_append(dev, cull, draw, frustum);
  record_args(dev, cull, draw);
  dev->bind_program(kInvalidDeviceProgram);
  return true;
}

void draw_listed_instances(const RenderDevice *dev,
                           DeviceGeometryHandle geometry,
                           const InstanceCullDraw &draw,
                           ShaderParam list) noexcept {
  if (draw.instanceCount == 0U) {
    return;
  }
  float value[4] = {};
  list_param(draw, value);
  dev->set_param_vec4(list, value);
  dev->bind_storage_buffer(kListedInstancesUnit, draw.instances,
                           StorageAccess::Read);
  dev->bind_storage_buffer(kListedWordsUnit, draw.words, StorageAccess::Read);
  dev->draw_indexed_indirect(geometry, draw.arguments, draw.view, 1U);
  unbind_units(dev, kListedInstancesUnit, kListedWordsUnit);
}

} // namespace engine::renderer

// Records the GPU instance culling dispatches and the indirect draws that
// read them, declared in instance_cull.h; the programs' lifecycle is in
// instance_cull.cpp.

#include "instance_cull.h"

#include "front_face.h"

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
/// The sampler unit the occlusion dispatch reads the depth pyramid on
/// (instance_occlusion.sh).
constexpr std::uint32_t kPyramidUnit = 2U;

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

/// The parameters both culling programs take, and their values for one
/// dispatch.
struct CullParams final {
  ShaderParam planes{};
  ShaderParam center{};
  ShaderParam extents{};
  ShaderParam draw{};
  ShaderParam list{};
};

void set_cull_params(const RenderDevice *dev, const CullParams &params,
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
  dev->set_param_vec4_array(params.planes, planes, 6);
  dev->set_param_vec4(params.center, center);
  dev->set_param_vec4(params.extents, extents);
  dev->set_param_vec4(params.draw, run);
  dev->set_param_vec4(params.list, list);
}

/// Binds `occlusion`'s pyramid and uploads its parameters to the bound
/// program, and the occluded view's list as `occludedList`.
void bind_pyramid(const RenderDevice *dev, const PyramidParams &params,
                  ShaderParam occludedList, const InstanceCullDraw &draw,
                  const InstanceOcclusion &occlusion) noexcept {
  dev->bind_texture_slot(kPyramidUnit, occlusion.pyramid);
  dev->set_param_i32(params.pyramid, static_cast<std::int32_t>(kPyramidUnit));
  dev->set_param_mat4(params.viewProjection,
                      &occlusion.viewProjection.columns[0].x);
  const float depth[4] = {static_cast<float>(occlusion.width),
                          static_cast<float>(occlusion.height),
                          static_cast<float>(occlusion.levels), 0.0F};
  const float clip[4] = {occlusion.depthZeroToOne ? 1.0F : 0.0F,
                         occlusion.originBottomLeft ? 1.0F : 0.0F, 0.0F, 0.0F};
  dev->set_param_vec4(params.depth, depth);
  dev->set_param_vec4(params.clip, clip);
  InstanceCullDraw occluded = draw;
  occluded.view = occlusion.occludedView;
  float list[4] = {};
  list_param(occluded, list);
  dev->set_param_vec4(occludedList, list);
}

void record_append(const RenderDevice *dev, const InstanceCullProgram &cull,
                   const InstanceCullDraw &draw, const math::Frustum &frustum,
                   const InstanceOcclusion *occlusion) noexcept {
  CullParams params{cull.planes, cull.center, cull.extents, cull.draw,
                    cull.list};
  const bool occludes = instance_cull_occludes(cull, draw, occlusion);
  if (occludes) {
    const InstanceOcclusionProgram &program = cull.occlusion;
    dev->bind_program(program.program);
    bind_pyramid(dev, program.pyramid, program.occludedList, draw, *occlusion);
    params = {program.planes, program.center, program.extents, program.draw,
              program.list};
  } else {
    dev->bind_program(cull.program);
  }
  set_cull_params(dev, params, draw, frustum);
  dev->bind_storage_buffer(kInstancesUnit, draw.instances, StorageAccess::Read);
  dev->bind_storage_buffer(kWordsUnit, draw.words, StorageAccess::ReadWrite);
  dev->dispatch((draw.instanceCount + kGroupSize - 1U) / kGroupSize, 1U, 1U);
  unbind_units(dev, kInstancesUnit, kWordsUnit);
  if (occludes) {
    dev->bind_texture_slot(kPyramidUnit, kInvalidDeviceTexture);
  }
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

bool instance_cull_occludes(const InstanceCullProgram &cull,
                            const InstanceCullDraw &draw,
                            const InstanceOcclusion *occlusion) noexcept {
  return cull.occlusion.available && (occlusion != nullptr) &&
         (occlusion->pyramid != kInvalidDeviceTexture) &&
         (occlusion->levels > 0) && (occlusion->width > 0) &&
         (occlusion->height > 0) && (occlusion->occludedView < draw.views) &&
         (occlusion->occludedView != draw.view);
}

bool record_instance_reveal(const RenderDevice *dev,
                            const InstanceCullProgram &cull,
                            const InstanceCullDraw &draw,
                            const InstanceOcclusion &occlusion) noexcept {
  if (!cull.available || !fits_uniform(draw) ||
      !instance_cull_occludes(cull, draw, &occlusion)) {
    return false;
  }
  const InstanceOcclusionProgram &program = cull.occlusion;
  const math::Vec3 &c = draw.boundsCenter;
  const math::Vec3 &h = draw.boundsHalfExtents;
  const float center[4] = {c.x, c.y, c.z, 0.0F};
  const float extents[4] = {h.x, h.y, h.z, 0.0F};
  float list[4] = {};
  list_param(draw, list);
  dev->bind_program(program.revealProgram);
  bind_pyramid(dev, program.revealPyramid, program.revealOccludedList, draw,
               occlusion);
  dev->set_param_vec4(program.revealCenter, center);
  dev->set_param_vec4(program.revealExtents, extents);
  dev->set_param_vec4(program.revealList, list);
  dev->bind_storage_buffer(kInstancesUnit, draw.instances, StorageAccess::Read);
  dev->bind_storage_buffer(kWordsUnit, draw.words, StorageAccess::ReadWrite);
  // The occluded list holds at most the set's instances.
  dev->dispatch((draw.instanceCount + kGroupSize - 1U) / kGroupSize, 1U, 1U);
  unbind_units(dev, kInstancesUnit, kWordsUnit);
  dev->bind_texture_slot(kPyramidUnit, kInvalidDeviceTexture);
  record_args(dev, cull, draw);
  InstanceCullDraw occluded = draw;
  occluded.view = occlusion.occludedView;
  // Turning the occluded list into a draw nothing reads zeroes its
  // counter for the next frame's first phase.
  record_args(dev, cull, occluded);
  dev->bind_program(kInvalidDeviceProgram);
  return true;
}

bool record_instance_cull(const RenderDevice *dev,
                          const InstanceCullProgram &cull,
                          const InstanceCullDraw &draw,
                          const math::Frustum &frustum,
                          const InstanceOcclusion *occlusion) noexcept {
  if (!cull.available || !fits_uniform(draw)) {
    return false;
  }
  record_append(dev, cull, draw, frustum, occlusion);
  record_args(dev, cull, draw);
  dev->bind_program(kInvalidDeviceProgram);
  return true;
}

void draw_listed_instances(const RenderDevice *dev,
                           DeviceGeometryHandle geometry,
                           const InstanceCullDraw &draw, ShaderParam list,
                           ListedUnits units) noexcept {
  if (draw.instanceCount == 0U) {
    return;
  }
  float value[4] = {};
  list_param(draw, value);
  dev->set_param_vec4(list, value);
  dev->bind_storage_buffer(units.instances, draw.instances,
                           StorageAccess::Read);
  dev->bind_storage_buffer(units.words, draw.words, StorageAccess::Read);
  const FrontFaceScope frontFace(dev, draw.mirrored);
  dev->draw_indexed_indirect(geometry, draw.arguments, draw.view, 1U);
  unbind_units(dev, units.instances, units.words);
}

} // namespace engine::renderer

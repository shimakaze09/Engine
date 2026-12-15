// Implements World's Mesh Scatter accessors (world.h) and the scatter's
// rule and instances (mesh_scatter.h). A scatter mesh_scatter_is_valid
// refuses is never stored.

#include "engine/runtime/mesh_scatter.h"
#include "engine/runtime/world.h"

#include <cmath>

#include "engine/core/logging.h"
#include "engine/core/rng.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"

#include "world_component_access.h"

namespace engine::runtime {

namespace {

/// 2 pi in binary32, the yaw's range.
constexpr float kTwoPi = 6.28318530717958647692F;

bool finite_non_negative(float value) noexcept {
  return std::isfinite(value) && (value >= 0.0F);
}

} // namespace

bool mesh_scatter_is_valid(const MeshScatterComponent &scatter) noexcept {
  return (scatter.count <= kMaxMeshScatterInstances) &&
         finite_non_negative(scatter.size.x) &&
         finite_non_negative(scatter.size.y) &&
         finite_non_negative(scatter.size.z) &&
         std::isfinite(scatter.minScale) && std::isfinite(scatter.maxScale) &&
         (scatter.minScale > 0.0F) && (scatter.minScale <= scatter.maxScale);
}

MeshScatterInstance mesh_scatter_instance(const MeshScatterComponent &scatter,
                                          std::uint32_t index) noexcept {
  // The seed fills the high word and the index the low one, and splitmix64
  // spreads the pair over the whole stream, so neighbouring indices and
  // neighbouring seeds give unrelated instances.
  core::Rng rng = core::rng_from_seed(
      (static_cast<std::uint64_t>(scatter.seed) << 32U) | index);
  MeshScatterInstance instance{};
  instance.position =
      math::Vec3((core::rng_next_float(&rng) - 0.5F) * scatter.size.x,
                 (core::rng_next_float(&rng) - 0.5F) * scatter.size.y,
                 (core::rng_next_float(&rng) - 0.5F) * scatter.size.z);
  // Both draws happen whatever the settings, so turning yaw off or
  // narrowing the scale range moves no instance.
  const float yaw = core::rng_next_float(&rng) * kTwoPi;
  const float scale = core::rng_next_float(&rng);
  instance.yaw = scatter.randomYaw ? yaw : 0.0F;
  instance.scale =
      scatter.minScale + ((scatter.maxScale - scatter.minScale) * scale);
  return instance;
}

math::Mat4
mesh_scatter_instance_matrix(const MeshScatterInstance &instance) noexcept {
  return math::compose_trs(
      instance.position,
      math::from_axis_angle(math::Vec3(0.0F, 1.0F, 0.0F), instance.yaw),
      math::Vec3(instance.scale, instance.scale, instance.scale));
}

bool World::add_mesh_scatter(Entity entity,
                             const MeshScatterComponent &component) noexcept {
  if (!mesh_scatter_is_valid(component)) {
    core::log_message(core::LogLevel::Error, "world",
                      "add_mesh_scatter: the count, box or scale range is out "
                      "of range; the scatter is unchanged");
    return false;
  }
  return static_cast<bool>(add_component_checked(
      m_meshScatters, entity, component, "add_mesh_scatter"));
}

bool World::remove_mesh_scatter(Entity entity) noexcept {
  return remove_component_checked(m_meshScatters, entity,
                                  "remove_mesh_scatter");
}

bool World::get_mesh_scatter(
    Entity entity, MeshScatterComponent *outComponent) const noexcept {
  return get_component_checked(m_meshScatters, entity, outComponent,
                               "get_mesh_scatter");
}

const MeshScatterComponent *
World::get_mesh_scatter_ptr(Entity entity) const noexcept {
  return get_component_ptr_checked(m_meshScatters, entity);
}

MeshScatterComponent *World::get_mesh_scatter_ptr(Entity entity) noexcept {
  return get_component_ptr_checked(m_meshScatters, entity);
}

} // namespace engine::runtime

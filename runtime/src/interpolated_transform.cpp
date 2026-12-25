// Implements interpolated_transform.h on the World's history of matrices.

#include "engine/runtime/interpolated_transform.h"

#include "engine/math/transform.h"

namespace engine::runtime {

math::Mat4 interpolated_world_matrix(const World &world, Entity entity,
                                     const WorldTransform &current,
                                     float alpha) noexcept {
  const math::Mat4 *previous =
      (alpha < 1.0F) ? world.get_previous_world_matrix(entity) : nullptr;
  return (previous != nullptr)
             ? math::interpolate_transform(*previous, current.matrix, alpha)
             : current.matrix;
}

math::Vec3 interpolated_world_position(const World &world, Entity entity,
                                       float alpha) noexcept {
  const WorldTransform *current = world.get_world_transform_read_ptr(entity);
  if (current == nullptr) {
    return math::Vec3();
  }
  const math::Vec4 place =
      interpolated_world_matrix(world, entity, *current, alpha).columns[3];
  return math::Vec3(place.x, place.y, place.z);
}

} // namespace engine::runtime

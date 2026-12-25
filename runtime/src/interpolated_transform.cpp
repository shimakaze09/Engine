// Implements interpolated_world_matrix (interpolated_transform.h) on the
// World's history of matrices.

#include "interpolated_transform.h"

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

} // namespace engine::runtime

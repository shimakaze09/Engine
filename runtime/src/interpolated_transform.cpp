// Implements interpolated_world_matrix (interpolated_transform.h): the
// position and scale blend linearly and the rotation spherically.

#include "interpolated_transform.h"

#include "engine/math/quat.h"
#include "engine/math/transform.h"

namespace engine::runtime {

math::Mat4 interpolated_world_matrix(const World &world, Entity entity,
                                     const WorldTransform &current,
                                     float alpha) noexcept {
  math::Vec3 previousPosition{};
  math::Quat previousRotation{};
  math::Vec3 previousScale{};
  if ((alpha >= 1.0F) ||
      !world.get_previous_world_trs(entity, &previousPosition,
                                    &previousRotation, &previousScale)) {
    return current.matrix;
  }
  return math::compose_trs(
      math::add(
          previousPosition,
          math::mul(math::sub(current.position, previousPosition), alpha)),
      math::slerp(previousRotation, current.rotation, alpha),
      math::add(previousScale,
                math::mul(math::sub(current.scale, previousScale), alpha)));
}

} // namespace engine::runtime

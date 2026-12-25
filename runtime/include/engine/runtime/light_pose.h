// Declares where a light is and which way it points in the world: the one
// derivation the renderer's light collection and the editor's light
// gizmos share, so a gizmo lies on the light it draws and both on the lamp's
// mesh, between two fixed steps as well.

#pragma once

#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/runtime/interpolated_transform.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// A light's world position and aim.
struct LightPose final {
  math::Vec3 position = math::Vec3(0.0F, 0.0F, 0.0F);
  math::Vec3 direction = math::Vec3(0.0F, 0.0F, 0.0F);
};

/// The pose of a light on `entity` whose component points along
/// `localDirection`, `alpha` of the way through the last fixed step (1 is its
/// end): the place of the matrix the entity's mesh is drawn with by then
/// (interpolated_world_matrix), and the direction as that turns the mesh
/// (math::turned_direction), so a beam leaves a mirrored lamp where its mesh
/// points. Not normalized; the renderer normalizes. An entity without a world
/// transform lights from the origin along the direction as authored.
inline LightPose light_world_pose(const World &world, Entity entity,
                                  const math::Vec3 &localDirection,
                                  float alpha) noexcept {
  const WorldTransform *worldTransform =
      world.get_world_transform_read_ptr(entity);
  if (worldTransform == nullptr) {
    return LightPose{math::Vec3(0.0F, 0.0F, 0.0F), localDirection};
  }
  const math::Mat4 model =
      interpolated_world_matrix(world, entity, *worldTransform, alpha);
  const math::Vec4 &place = model.columns[3];
  return LightPose{
      math::Vec3(place.x, place.y, place.z),
      math::turned_direction(model, worldTransform->rotation, localDirection)};
}

} // namespace engine::runtime

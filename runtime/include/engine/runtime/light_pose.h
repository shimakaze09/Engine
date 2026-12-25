// Declares where a light is and which way it points in the world: the one
// derivation the renderer's light collection and the editor's light
// gizmos share, so both aim a light the way the lamp's mesh is turned. The
// collection hands it the matrix that mesh is drawn with between two fixed
// steps; the gizmos stand where the last step ended.

#pragma once

#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// A light's world position and aim.
struct LightPose final {
  math::Vec3 position = math::Vec3(0.0F, 0.0F, 0.0F);
  math::Vec3 direction = math::Vec3(0.0F, 0.0F, 0.0F);
};

/// The pose of a light pointing along `localDirection` on an entity drawn
/// with `model`, whose world rotation is `rotation`: the matrix's place, and
/// the direction as it turns the entity's mesh (math::turned_direction), so a
/// beam leaves a mirrored lamp where its mesh points. Not normalized; the
/// renderer normalizes.
inline LightPose light_pose(const math::Mat4 &model, const math::Quat &rotation,
                            const math::Vec3 &localDirection) noexcept {
  const math::Vec4 &place = model.columns[3];
  return LightPose{math::Vec3(place.x, place.y, place.z),
                   math::turned_direction(model, rotation, localDirection)};
}

/// The pose of a light on `entity` whose component points along
/// `localDirection`, by the entity's world matrix now. An entity without a
/// world transform lights from the origin along the direction as authored.
inline LightPose light_world_pose(const World &world, Entity entity,
                                  const math::Vec3 &localDirection) noexcept {
  const WorldTransform *worldTransform =
      world.get_world_transform_read_ptr(entity);
  if (worldTransform == nullptr) {
    return LightPose{math::Vec3(0.0F, 0.0F, 0.0F), localDirection};
  }
  return light_pose(worldTransform->matrix, worldTransform->rotation,
                    localDirection);
}

} // namespace engine::runtime

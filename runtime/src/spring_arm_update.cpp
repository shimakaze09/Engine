// Implements spring arm update behavior for the Engine runtime world.

#include "engine/runtime/spring_arm_update.h"

#include <cmath>

#include "engine/core/logging.h"
#include "engine/math/interpolation.h"
#include "engine/math/quat.h"
#include "engine/math/vec3.h"
#include "engine/physics/physics_query.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// Advances spring-arm cameras. The pivot composes the hierarchy world
/// transform with the entity-local offset (scaled, then rotated, matching
/// T*R*S child composition; falls back to the local transform when no world
/// transform exists). The camera trails along the world-rotated local +Z.
/// When collision is enabled, a sphere sweep from the pivot (skipping the
/// owning entity and its compound body) clamps the arm to the first hit so
/// the camera never lags through geometry; lag smoothing still governs how
/// the arm extends back toward the authored length. The arm places the
/// active CameraComponent on the same entity, which supplies the lens
/// (fov/near/far), priority and blend speed -- the authored third-person
/// rig. Without an active Camera on the entity the arm publishes nothing:
/// only a Camera renders the game.
void update_spring_arm_cameras(World &world, float dt) noexcept {
  CameraManager &camMgr = world.camera_manager();

  world.for_each<SpringArmComponent>([&](core::Entity entity,
                                         const SpringArmComponent &arm) {
    // A spring arm places the entity's Camera; with no active Camera on
    // the entity it renders nothing, as only a Camera renders the game.
    const CameraComponent *camComp = world.get_camera_component_ptr(entity);
    if ((camComp == nullptr) || !camComp->active) {
      static_cast<void>(camMgr.pop_camera(entity));
      return;
    }
    math::Vec3 worldPos{};
    math::Quat worldRot{};
    math::Vec3 worldScale(1.0F, 1.0F, 1.0F);
    const WorldTransform *worldTransform =
        world.get_world_transform_read_ptr(entity);
    if (worldTransform != nullptr) {
      worldPos = worldTransform->position;
      worldRot = worldTransform->rotation;
      worldScale = worldTransform->scale;
    } else {
      math::Transform transform{};
      if (!world.get_transform(entity, &transform)) {
        return;
      }
      worldPos = transform.position;
      worldRot = transform.rotation;
      worldScale = transform.scale;
    }

    const math::Vec3 scaledOffset(arm.offset.x * worldScale.x,
                                  arm.offset.y * worldScale.y,
                                  arm.offset.z * worldScale.z);
    const math::Vec3 worldOffset =
        math::rotate_vector(scaledOffset, worldRot);
    const math::Vec3 pivot(worldPos.x + worldOffset.x,
                           worldPos.y + worldOffset.y,
                           worldPos.z + worldOffset.z);

    const math::Vec3 localBack(0.0F, 0.0F, 1.0F);
    const math::Vec3 armDir =
        math::normalize(math::rotate_vector(localBack, worldRot));

    auto *armPtr = world.get_spring_arm_ptr(entity);
    if (armPtr == nullptr) {
      return;
    }

    float desiredLen = arm.armLength;
    bool clipped = false;
    if (arm.collisionEnabled && (desiredLen > 0.0F)) {
      physics::SweepHit hit{};
      if (sweep_sphere(world, pivot, arm.collisionRadius, armDir, desiredLen,
                       &hit, 0xFFFFFFFFU, entity) &&
          (hit.distance < desiredLen)) {
        desiredLen = hit.distance;
        clipped = true;
      }
    }

    // An exponential approach, so the arm closes the same share of the gap
    // per second whatever the fixed step is.
    float nextLength = math::exp_decay(armPtr->currentLength, desiredLen,
                                       arm.lagSpeed, dt);
    if (clipped && (desiredLen < nextLength)) {
      nextLength = desiredLen;
    }
    armPtr->currentLength = nextLength;

    const float len = armPtr->currentLength;
    const math::Vec3 camPos(pivot.x + armDir.x * len, pivot.y + armDir.y * len,
                            pivot.z + armDir.z * len);

    CameraEntry entry{};
    entry.position = camPos;
    entry.target = pivot;
    entry.up = math::Vec3(0.0F, 1.0F, 0.0F);
    entry.fovRadians = camComp->fovRadians;
    entry.nearPlane = camComp->nearPlane;
    entry.farPlane = camComp->farPlane;
    entry.projection = camComp->projection;
    entry.orthographicSize = camComp->orthographicSize;
    entry.cullingMask = camComp->cullingMask;
    entry.blendSpeed = camComp->blendSpeed;

    camMgr.push_camera(entity, entry, camComp->priority);
  });
}

} // namespace engine::runtime

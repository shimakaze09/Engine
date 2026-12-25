// Holds each authored third-person rig's camera behind its pivot: where the
// arm lies, how far it reaches before something stands in the way, and how it
// eases back out, published into the World's CameraManager.

#include "engine/runtime/spring_arm_update.h"

#include "engine/math/interpolation.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/physics/physics_query.h"
#include "engine/runtime/camera_component_update.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

namespace {

/// The line an arm lies along, in world space.
struct ArmLine final {
  math::Vec3 pivot;     ///< The point the arm turns about.
  math::Vec3 direction; ///< Unit vector from the pivot towards the camera.
};

/// Where `arm` lies on `entity`. The pivot composes the hierarchy world
/// transform with the entity-local offset (scaled, then rotated, matching
/// T*R*S child composition; falls back to the local transform when no world
/// transform exists). The camera trails along the entity's +Z axis, mirrored
/// with the entity (math::facing_rotation). False when the entity has no
/// transform.
bool arm_line_of(const World &world, core::Entity entity,
                 const SpringArmComponent &arm, ArmLine *outLine) noexcept {
  math::Transform placed{};
  const WorldTransform *worldTransform =
      world.get_world_transform_read_ptr(entity);
  if (worldTransform != nullptr) {
    placed.position = worldTransform->position;
    placed.rotation = worldTransform->rotation;
    placed.scale = worldTransform->scale;
  } else if (!world.get_transform(entity, &placed)) {
    return false;
  }
  const math::Vec3 scaledOffset(arm.offset.x * placed.scale.x,
                                arm.offset.y * placed.scale.y,
                                arm.offset.z * placed.scale.z);
  outLine->pivot = math::add(
      placed.position, math::rotate_vector(scaledOffset, placed.rotation));
  outLine->direction = math::normalize(
      math::back(math::facing_rotation(placed.rotation, placed.scale)));
  return true;
}

/// The length `arm` comes to rest at along `line`: its armLength or, with
/// collision on, the way a sphere swept from the pivot goes before it meets
/// a collider that is not of the entity's own body.
float resting_length(const World &world, core::Entity entity,
                     const SpringArmComponent &arm,
                     const ArmLine &line) noexcept {
  if (!arm.collisionEnabled || !(arm.armLength > 0.0F)) {
    return arm.armLength;
  }
  physics::SweepHit hit{};
  const bool met =
      sweep_sphere(world, line.pivot, arm.collisionRadius, line.direction,
                   arm.armLength, &hit, 0xFFFFFFFFU, entity);
  return (met && (hit.distance < arm.armLength)) ? hit.distance : arm.armLength;
}

/// The arm's length `dt` seconds on. It comes in at once before what stands
/// in the way, so the camera never lags through geometry, and otherwise
/// closes the same share of the gap per second whatever the step is.
float length_after(const SpringArmComponent &arm, float resting,
                   float dt) noexcept {
  if (!(arm.currentLength >= 0.0F)) {
    return resting;
  }
  const float eased =
      math::exp_decay(arm.currentLength, resting, arm.lagSpeed, dt);
  const bool blocked = resting < arm.armLength;
  return (blocked && (resting < eased)) ? resting : eased;
}

/// How near ahead a camera's target may be. A direction taken between two
/// places closer than this would magnify their rounding.
constexpr float kNearestTarget = 1.0F;

/// What a camera at `eye`, `length` along `line`, looks at: the pivot or,
/// with the pivot less than a metre ahead, the point a metre ahead. That lies
/// the same way and stays clear of the eye when the arm has no length left.
math::Vec3 target_of(const ArmLine &line, const math::Vec3 &eye,
                     float length) noexcept {
  const bool pressedIn = (length >= 0.0F) && (length < kNearestTarget);
  return pressedIn ? math::sub(eye, math::mul(line.direction, kNearestTarget))
                   : line.pivot;
}

} // namespace

/// The arm places the active CameraComponent on the same entity, which
/// supplies the lens (fov/near/far), priority and blend speed -- the
/// authored third-person rig. Without an active Camera on the entity the arm
/// publishes nothing: only a Camera renders the game.
void update_spring_arm_cameras(World &world, float dt) noexcept {
  CameraManager &cameras = world.camera_manager();

  world.for_each<SpringArmComponent>([&](core::Entity entity,
                                         const SpringArmComponent &) {
    SpringArmComponent *arm = world.get_spring_arm_ptr(entity);
    if (arm == nullptr) {
      return;
    }
    const CameraComponent *camera = world.get_camera_component_ptr(entity);
    if ((camera == nullptr) || !camera->active) {
      static_cast<void>(cameras.pop_camera(entity));
      arm->currentLength = math::kSpringArmNotPlaced;
      return;
    }
    ArmLine line{};
    if (!arm_line_of(world, entity, *arm, &line)) {
      return;
    }
    arm->currentLength =
        length_after(*arm, resting_length(world, entity, *arm, line), dt);
    const math::Vec3 eye =
        math::add(line.pivot, math::mul(line.direction, arm->currentLength));
    const math::Vec3 target = target_of(line, eye, arm->currentLength);
    cameras.push_camera(
        entity,
        camera_entry_of(*camera, eye, target, math::Vec3(0.0F, 1.0F, 0.0F)),
        camera->priority);
  });
}

} // namespace engine::runtime

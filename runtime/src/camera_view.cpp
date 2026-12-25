// Implements camera_view.h on the World's transforms and colliders.

#include "camera_view.h"

#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/physics/physics_query.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

namespace {

/// How near ahead a camera's target may be. A direction taken between two
/// places closer than this would magnify their rounding.
constexpr float kNearestTarget = 1.0F;

/// Where `entity` stands: its composed world transform or, before it has one,
/// its own. False when it has neither.
bool placed_transform(const World &world, core::Entity entity,
                      Transform *outPlaced) noexcept {
  const WorldTransform *composed = world.get_world_transform_read_ptr(entity);
  if (composed == nullptr) {
    return world.get_transform(entity, outPlaced);
  }
  outPlaced->position = composed->position;
  outPlaced->rotation = composed->rotation;
  outPlaced->scale = composed->scale;
  return true;
}

} // namespace

bool standing_view(const World &world, core::Entity entity,
                   CameraView *outView) noexcept {
  Transform placed{};
  if (!placed_transform(world, entity, &placed)) {
    return false;
  }
  const math::Quat facing =
      math::facing_rotation(placed.rotation, placed.scale);
  outView->eye = placed.position;
  outView->target = math::add(placed.position, math::forward(facing));
  outView->up = math::up(facing);
  return true;
}

bool arm_line_of(const World &world, core::Entity entity,
                 const SpringArmComponent &arm, ArmLine *outLine) noexcept {
  Transform placed{};
  if (!placed_transform(world, entity, &placed)) {
    return false;
  }
  const math::Vec3 offset(arm.offset.x * placed.scale.x,
                          arm.offset.y * placed.scale.y,
                          arm.offset.z * placed.scale.z);
  outLine->pivot =
      math::add(placed.position, math::rotate_vector(offset, placed.rotation));
  outLine->direction = math::normalize(
      math::back(math::facing_rotation(placed.rotation, placed.scale)));
  return true;
}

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

CameraView view_along_arm(const ArmLine &line, float length) noexcept {
  CameraView view{};
  view.eye = math::add(line.pivot, math::mul(line.direction, length));
  const bool pressedIn = (length >= 0.0F) && (length < kNearestTarget);
  view.target =
      pressedIn ? math::sub(view.eye, math::mul(line.direction, kNearestTarget))
                : line.pivot;
  view.up = math::Vec3(0.0F, 1.0F, 0.0F);
  return view;
}

CameraEntry camera_entry_of(const CameraComponent &camera,
                            const CameraView &view) noexcept {
  CameraEntry entry{};
  entry.position = view.eye;
  entry.target = view.target;
  entry.up = view.up;
  entry.fovRadians = camera.fovRadians;
  entry.nearPlane = camera.nearPlane;
  entry.farPlane = camera.farPlane;
  entry.projection = camera.projection;
  entry.orthographicSize = camera.orthographicSize;
  entry.cullingMask = camera.cullingMask;
  entry.overlayMask = camera.overlayMask;
  entry.blendSpeed = camera.blendSpeed;
  return entry;
}

} // namespace engine::runtime

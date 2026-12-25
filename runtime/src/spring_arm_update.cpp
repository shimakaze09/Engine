// Holds each authored third-person rig's camera behind its pivot: brings the
// arm in before what stands in its way, eases it back out, and publishes the
// view from its end into the World's CameraManager.

#include "engine/runtime/spring_arm_update.h"

#include "camera_view.h"
#include "engine/math/interpolation.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

namespace {

/// The arm's length `dt` seconds on. It comes in at once before what stands
/// in the way, so the camera never lags through geometry, and otherwise
/// closes the same share of the gap per second whatever the step is; one
/// with no lag speed does not lag at all.
float length_after(const SpringArmComponent &arm, float resting,
                   float dt) noexcept {
  if (!(arm.currentLength >= 0.0F) || !(arm.lagSpeed > 0.0F)) {
    return resting;
  }
  const float eased =
      math::exp_decay(arm.currentLength, resting, arm.lagSpeed, dt);
  const bool blocked = resting < arm.armLength;
  return (blocked && (resting < eased)) ? resting : eased;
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
    static_cast<void>(cameras.push_camera(
        entity,
        camera_entry_of(*camera, view_along_arm(line, arm->currentLength)),
        camera->priority));
  });
}

} // namespace engine::runtime

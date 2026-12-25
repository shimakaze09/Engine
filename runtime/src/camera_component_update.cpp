// Implements authored CameraComponent publishing into CameraManager and the
// authoring-time active-camera selection query.

#include "engine/runtime/camera_component_update.h"

#include "camera_view.h"
#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/interpolated_transform.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

namespace {

/// The view of `entity`'s Camera as the last fixed step left it, which its
/// update publishes, or would with the Camera on: from the end of its spring
/// arm or, without one, from the entity. An arm that stands nowhere is taken
/// at rest. False when the entity has no transform.
bool stepped_view(const World &world, core::Entity entity,
                  CameraView *outView) noexcept {
  const SpringArmComponent *arm = world.get_spring_arm_ptr(entity);
  if (arm == nullptr) {
    return standing_view(world, entity, outView);
  }
  ArmLine line{};
  if (!arm_line_of(world, entity, *arm, &line)) {
    return false;
  }
  const bool placed = arm->currentLength >= 0.0F;
  *outView =
      view_along_arm(line, placed ? arm->currentLength
                                  : resting_length(world, entity, *arm, line));
  return true;
}

/// Takes `view`, as the last fixed step left it, back to where `entity` is
/// drawn `alpha` of the way through that step: it moves and turns with the
/// entity, except that an arm's camera stays level.
void carry_back(const World &world, core::Entity entity, float alpha,
                CameraView *view) noexcept {
  const WorldTransform *step = world.get_world_transform_read_ptr(entity);
  if ((step == nullptr) || !(alpha < 1.0F)) {
    return;
  }
  // Turned back as the matrix is, not taken from it, which below a stretched
  // parent would give the camera another pitch.
  const math::Mat4 drawn =
      interpolated_world_matrix(world, entity, *step, alpha);
  const math::Quat turn = math::turn_between(step->matrix, drawn);
  const math::Vec3 place(drawn.columns[3].x, drawn.columns[3].y,
                         drawn.columns[3].z);
  const auto carried = [&](const math::Vec3 &point) noexcept {
    const math::Vec3 fromEntity = math::sub(point, step->position);
    return math::add(place, math::rotate_vector(fromEntity, turn));
  };
  view->eye = carried(view->eye);
  view->target = carried(view->target);
  if (!world.has_spring_arm(entity)) {
    view->up = math::rotate_vector(view->up, turn);
  }
}

} // namespace

/// Derives each authored camera's pose from its world transform
/// (standing_view) and republishes it into CameraManager every frame so
/// authored cameras blend/prioritize/shake exactly like Lua-pushed
/// ones. dt is accepted for signature symmetry with update_spring_arm_cameras
/// (CameraManager's own evaluate() owns all time-based blending); the pose
/// push itself is instantaneous.
void update_persistent_cameras(World &world, float dt) noexcept {
  static_cast<void>(dt);
  CameraManager &camMgr = world.camera_manager();

  world.for_each<CameraComponent>([&](core::Entity entity,
                                      const CameraComponent &camera) {
    // A same-entity SpringArmComponent already published this owner's pose
    // (and read this CameraComponent for lens/priority/blend) earlier this
    // frame; pushing again here with the Transform-derived pose instead of
    // the spring arm's collision-aware boom would silently fight it.
    if (world.has_spring_arm(entity)) {
      return;
    }

    if (!camera.active) {
      static_cast<void>(camMgr.pop_camera(entity));
      return;
    }

    CameraView view{};
    if (!standing_view(world, entity, &view)) {
      return;
    }
    static_cast<void>(camMgr.push_camera(entity, camera_entry_of(camera, view),
                                         camera.priority));
  });
}

void cut_cameras(World &world) noexcept {
  world.camera_manager().cut();
  world.for_each<SpringArmComponent>(
      [&world](core::Entity entity, const SpringArmComponent &) noexcept {
        SpringArmComponent *arm = world.get_spring_arm_ptr(entity);
        if (arm != nullptr) {
          arm->currentLength = math::kSpringArmNotPlaced;
        }
      });
}

core::Entity find_authored_active_camera(const World &world,
                                         std::uint32_t *outTieCount) noexcept {
  core::Entity best = kInvalidEntity;
  float bestPriority = 0.0F;
  std::uint32_t tieCount = 0U;

  world.for_each<CameraComponent>([&](core::Entity entity,
                                      const CameraComponent &camera) {
    if (!camera.active) {
      return;
    }
    if (best == kInvalidEntity) {
      best = entity;
      bestPriority = camera.priority;
      tieCount = 0U;
    } else if (camera.priority > bestPriority) {
      best = entity;
      bestPriority = camera.priority;
      tieCount = 0U;
    } else if (camera.priority == bestPriority) {
      ++tieCount;
    }
  });

  if (outTieCount != nullptr) {
    *outTieCount = tieCount;
  }
  return best;
}

bool camera_component_pose(const World &world, core::Entity entity, float alpha,
                           renderer::CameraState *outState) noexcept {
  const CameraComponent *camera = world.get_camera_component_ptr(entity);
  CameraView view{};
  if ((outState == nullptr) || (camera == nullptr) ||
      !stepped_view(world, entity, &view)) {
    return false;
  }
  carry_back(world, entity, alpha, &view);
  *outState = camera_state_of(camera_entry_of(*camera, view));
  return true;
}

renderer::CameraState camera_state_of(const CameraEntry &entry) noexcept {
  renderer::CameraState state{};
  state.position = entry.position;
  state.target = entry.target;
  state.up = entry.up;
  state.fovRadians = entry.fovRadians;
  state.nearPlane = entry.nearPlane;
  state.farPlane = entry.farPlane;
  state.projection = entry.projection;
  state.orthographicSize = entry.orthographicSize;
  state.cullingMask = entry.cullingMask;
  state.overlayMask = entry.overlayMask;
  return state;
}

bool world_has_active_camera(const World &world) noexcept {
  bool any = false;
  world.for_each<CameraComponent>(
      [&any](Entity, const CameraComponent &camera) noexcept {
        any = any || camera.active;
      });
  return any;
}

} // namespace engine::runtime

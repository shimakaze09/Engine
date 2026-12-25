// Implements authored CameraComponent publishing into CameraManager and the
// authoring-time active-camera selection query.

#include "engine/runtime/camera_component_update.h"

#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/interpolated_transform.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

namespace {

/// Shared -Z-forward/+Y-up pose derivation (matches SceneCaptureComponent's
/// convention -- see engine_frame_collect.cpp's collect_scene_captures) used
/// by both update_persistent_cameras and the editor's camera_component_pose
/// query, so the convention lives in exactly one place. The rotation is the
/// one a view goes by (math::facing_rotation), so a camera on a mirrored
/// object looks the way its model points. False when the entity carries
/// neither a WorldTransform nor a local Transform.
bool derive_pose_from_transform(const World &world, core::Entity entity,
                                math::Vec3 *outPosition,
                                math::Quat *outRotation) noexcept {
  const WorldTransform *worldTransform =
      world.get_world_transform_read_ptr(entity);
  if (worldTransform != nullptr) {
    *outPosition = worldTransform->position;
    *outRotation =
        math::facing_rotation(worldTransform->rotation, worldTransform->scale);
    return true;
  }

  Transform local{};
  if (!world.get_transform(entity, &local)) {
    return false;
  }
  *outPosition = local.position;
  *outRotation = math::facing_rotation(local.rotation, local.scale);
  return true;
}

} // namespace

/// Derives each authored camera's pose from its world transform (looking
/// along the rotated -Z axis, up is the rotated +Y axis, matching
/// SceneCaptureComponent's convention -- see engine_frame_collect.cpp's
/// collect_scene_captures) and republishes it into CameraManager every
/// frame so authored cameras blend/prioritize/shake exactly like Lua-pushed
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

    math::Vec3 position(0.0F, 0.0F, 0.0F);
    math::Quat rotation{};
    if (!derive_pose_from_transform(world, entity, &position, &rotation)) {
      return;
    }

    const CameraEntry entry = camera_entry_of(
        camera, position, math::add(position, math::forward(rotation)),
        math::up(rotation));
    static_cast<void>(camMgr.push_camera(entity, entry, camera.priority));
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
  if (outState == nullptr) {
    return false;
  }
  const CameraComponent *camera = world.get_camera_component_ptr(entity);
  if (camera == nullptr) {
    return false;
  }

  math::Vec3 position(0.0F, 0.0F, 0.0F);
  math::Quat rotation{};
  if (!derive_pose_from_transform(world, entity, &position, &rotation)) {
    return false;
  }
  const WorldTransform *step = world.get_world_transform_read_ptr(entity);
  if ((step != nullptr) && (alpha < 1.0F)) {
    // Turned back as the matrix is, not taken from it, which below a
    // stretched parent would give the camera another pitch.
    const math::Mat4 drawn =
        interpolated_world_matrix(world, entity, *step, alpha);
    const math::Vec4 &place = drawn.columns[3];
    position = math::Vec3(place.x, place.y, place.z);
    rotation = math::mul(math::turn_between(step->matrix, drawn), rotation);
  }

  renderer::CameraState state{};
  state.position = position;
  state.target = math::add(position, math::forward(rotation));
  state.up = math::up(rotation);
  state.fovRadians = camera->fovRadians;
  state.nearPlane = camera->nearPlane;
  state.farPlane = camera->farPlane;
  state.projection = camera->projection;
  state.orthographicSize = camera->orthographicSize;
  state.cullingMask = camera->cullingMask;
  state.overlayMask = camera->overlayMask;
  *outState = state;
  return true;
}

CameraEntry camera_entry_of(const math::CameraComponent &camera,
                            const math::Vec3 &position,
                            const math::Vec3 &target,
                            const math::Vec3 &up) noexcept {
  CameraEntry entry{};
  entry.position = position;
  entry.target = target;
  entry.up = up;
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

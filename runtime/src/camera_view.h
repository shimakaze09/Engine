// Says where an entity's Camera looks from and at: from the entity, the way
// it faces, or from the end of its spring arm. The passes that publish the
// game's cameras and the pose an editor marks one at all go by it.

#pragma once

#include "engine/core/entity.h"
#include "engine/math/vec3.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/world_component_types.h"

namespace engine::runtime {

class World;

/// What a camera looks from and at, in world space.
struct CameraView final {
  math::Vec3 eye;
  math::Vec3 target; ///< Never the eye itself, so there is a way to look.
  math::Vec3 up;
};

/// The line a spring arm lies along, in world space.
struct ArmLine final {
  math::Vec3 pivot;     ///< The point the arm turns about.
  math::Vec3 direction; ///< Unit vector from the pivot towards the camera.
};

/// The view of a Camera that stands where `entity` does: along its -Z axis
/// with its +Y axis up (SceneCaptureComponent's convention, see
/// engine_frame_collect.cpp's collect_scene_captures), mirrored with it
/// (math::facing_rotation), so a camera on a mirrored object looks the way
/// its model points. False, and *outView untouched, when the entity has no
/// transform.
bool standing_view(const World &world, core::Entity entity,
                   CameraView *outView) noexcept;

/// Where `arm` lies on `entity`. The pivot is the arm's offset in the
/// entity's own space, scaled and turned as a child of it would be; the
/// camera trails along the entity's +Z axis, mirrored with it. False, and
/// *outLine untouched, when the entity has no transform.
bool arm_line_of(const World &world, core::Entity entity,
                 const SpringArmComponent &arm, ArmLine *outLine) noexcept;

/// The length `arm` comes to rest at along `line`: its armLength or, with
/// collision on, the way a sphere swept from the pivot goes before it meets
/// a collider that is not of the entity's own body.
float resting_length(const World &world, core::Entity entity,
                     const SpringArmComponent &arm,
                     const ArmLine &line) noexcept;

/// The view from `length` along `line`, the World's +Y axis up. It is turned
/// to the pivot or, with the pivot less than a metre ahead, to the point a
/// metre ahead: that lies the same way and stays clear of the eye when the
/// arm has no length left.
CameraView view_along_arm(const ArmLine &line, float length) noexcept;

/// The CameraManager entry of `camera` with `view`: its lens, projection,
/// layer masks and blend speed.
CameraEntry camera_entry_of(const CameraComponent &camera,
                            const CameraView &view) noexcept;

} // namespace engine::runtime

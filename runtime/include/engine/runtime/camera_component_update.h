// Declares the update pass that publishes authored CameraComponents into
// the World's CameraManager priority stack, and the authoring-time query
// that resolves which authored camera currently wins CameraManager's
// priority selection.

#pragma once

#include <cstdint>

#include "engine/core/entity.h"
#include "engine/renderer/camera.h"

namespace engine::runtime {

class World;
struct CameraEntry;

/// Publishes every active, non-SpringArm-owned CameraComponent's derived
/// pose (from the entity's world transform) into the World's CameraManager
/// priority stack for this frame. Entities that also carry a
/// SpringArmComponent are skipped here: update_spring_arm_cameras already
/// publishes their pose and reads the same CameraComponent for its lens and
/// priority/blend settings, so the two systems never race to push the same
/// owner. Call once per frame after update_spring_arm_cameras.
void update_persistent_cameras(World &world, float dt) noexcept;

/// Lets the next update and evaluation show the World's cameras at rest:
/// the live one fully live, with no hand-over from the one shown before, and
/// every spring arm at the length it comes to rest at. For a World in which
/// no time passes and none has, an editor's that is not playing, whose
/// cameras would otherwise be stuck on the way from what they showed.
void cut_cameras(World &world) noexcept;

/// Resolves which authored CameraComponent would currently win
/// CameraManager's priority selection (the active, highest-priority one, in
/// World::for_each dense order on ties -- the same tie-break
/// CameraManager::active_camera applies once cameras are actually pushed).
/// Unlike querying World::camera_manager() directly, this works whether or
/// not the pipeline has published the cameras since an edit, so editor
/// authoring UI can show selection/conflict state at once. Returns
/// kInvalidEntity when no CameraComponent is active. Writes the number of
/// *other* active cameras tied with the winner's priority to *outTieCount
/// when non-null (0 when unique or none).
core::Entity find_authored_active_camera(const World &world,
                                         std::uint32_t *outTieCount) noexcept;

/// True when the World holds an active CameraComponent, which is what the
/// camera manager publishes from.
bool world_has_active_camera(const World &world) noexcept;

/// Derives the renderer-facing pose (position/target/up/fov/near/far) the
/// entity's CameraComponent would publish -- the same -Z-forward/+Y-up
/// convention update_persistent_cameras uses -- without touching
/// CameraManager. Editor authoring helpers (the selected-camera frustum
/// gizmo) use this so the convention lives in exactly one place. `alpha` is
/// how far through the last fixed step: at 1 the pose is the published one,
/// before that it lies back with the matrix the entity's mesh is drawn with
/// by then (interpolated_world_matrix). False when the entity has no
/// CameraComponent or is not alive; *outState is untouched on failure.
bool camera_component_pose(const World &world, core::Entity entity, float alpha,
                           renderer::CameraState *outState) noexcept;

/// The CameraManager entry of `camera` posed at `position`, looking at
/// `target` with `up`: its lens, projection, culling mask and blend speed.
/// The authored camera and the spring arm publish through it. Cannot fail.
CameraEntry camera_entry_of(const math::CameraComponent &camera,
                            const math::Vec3 &position,
                            const math::Vec3 &target,
                            const math::Vec3 &up) noexcept;

/// The camera the renderer draws for a CameraManager evaluation: its pose,
/// lens, projection and culling mask. Cannot fail.
renderer::CameraState camera_state_of(const CameraEntry &entry) noexcept;

} // namespace engine::runtime

// Declares the update pass that holds each spring arm's Camera behind its
// pivot and publishes it into the World's CameraManager priority stack.

#pragma once

namespace engine::runtime {

class World;

/// Iterate all SpringArmComponents, compute camera boom positions from the
/// composed world transforms (with a sphere-sweep collision clamp when
/// enabled), and push the camera of each whose entity also has an active
/// CameraComponent to the world's CameraManager; an arm with no active
/// Camera publishes nothing and stands nowhere. An arm that stands nowhere
/// yet is stood at the length it comes to rest at; every later update eases
/// its length on by `dt` seconds, which 0 leaves as it is unless something
/// stands in the way. The camera looks the way its arm lies, also when
/// something close to the pivot leaves the arm no length.
/// Call once per fixed simulation step, after simulation for that step.
void update_spring_arm_cameras(World &world, float dt) noexcept;

} // namespace engine::runtime

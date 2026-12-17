// Implements the joint and sleep half of the scripting bridge: Lua's joint
// bindings reach physics through these, with a dead endpoint failing as the
// bridge's 0 id rather than reaching the solver.

#include "scripting_bridge_joints.h"

#include "engine/physics/physics.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/world.h"

#include <cstdint>

namespace engine::runtime {

namespace {

/// Folds the native kInvalidJointId onto the bridge's single 0 failure
/// sentinel; valid ids always carry a non-zero generation.
std::uint32_t normalize_joint_id(physics::JointId id) noexcept {
  return (id == physics::kInvalidJointId) ? 0U
                                          : static_cast<std::uint32_t>(id);
}

/// True when both joint endpoints are live in `world`.
bool joint_endpoints_alive(const World *world,
                           Entity entityA,
                           Entity entityB) noexcept {
  return (world != nullptr) && world->is_alive(entityA) &&
         world->is_alive(entityB);
}

std::uint32_t scripting_add_distance_joint(World *world,
                                           Entity entityA,
                                           Entity entityB,
                                           float distance) noexcept {
  if (!joint_endpoints_alive(world, entityA, entityB)) {
    return 0U;
  }
  return normalize_joint_id(
      add_distance_joint(*world, entityA, entityB, distance));
}

bool scripting_remove_joint(World *world,
                            std::uint32_t jointId) noexcept {
  if (world == nullptr) {
    return false;
  }
  return remove_joint(*world, static_cast<physics::JointId>(jointId));
}

std::uint32_t scripting_add_hinge_joint(World *world,
                                        Entity entityA,
                                        Entity entityB, float pivotX,
                                        float pivotY, float pivotZ,
                                        float axisX, float axisY,
                                        float axisZ) noexcept {
  if (!joint_endpoints_alive(world, entityA, entityB)) {
    return 0U;
  }
  const math::Vec3 pivot(pivotX, pivotY, pivotZ);
  const math::Vec3 axis(axisX, axisY, axisZ);
  return normalize_joint_id(
      add_hinge_joint(*world, entityA, entityB, pivot, axis));
}

std::uint32_t scripting_add_ball_socket_joint(World *world,
                                              Entity entityA,
                                              Entity entityB,
                                              float pivotX, float pivotY,
                                              float pivotZ) noexcept {
  if (!joint_endpoints_alive(world, entityA, entityB)) {
    return 0U;
  }
  const math::Vec3 pivot(pivotX, pivotY, pivotZ);
  return normalize_joint_id(
      add_ball_socket_joint(*world, entityA, entityB, pivot));
}

std::uint32_t scripting_add_slider_joint(World *world,
                                         Entity entityA,
                                         Entity entityB, float axisX,
                                         float axisY, float axisZ) noexcept {
  if (!joint_endpoints_alive(world, entityA, entityB)) {
    return 0U;
  }
  const math::Vec3 axis(axisX, axisY, axisZ);
  return normalize_joint_id(
      add_slider_joint(*world, entityA, entityB, axis));
}

std::uint32_t scripting_add_spring_joint(World *world,
                                         Entity entityA,
                                         Entity entityB,
                                         float restLength, float stiffness,
                                         float damping) noexcept {
  if (!joint_endpoints_alive(world, entityA, entityB)) {
    return 0U;
  }
  return normalize_joint_id(add_spring_joint(
      *world, entityA, entityB, restLength, stiffness, damping));
}

std::uint32_t scripting_add_fixed_joint(World *world,
                                        Entity entityA,
                                        Entity entityB) noexcept {
  if (!joint_endpoints_alive(world, entityA, entityB)) {
    return 0U;
  }
  return normalize_joint_id(
      add_fixed_joint(*world, entityA, entityB));
}

bool scripting_set_joint_limits(World *world, std::uint32_t jointId,
                                float minLimit, float maxLimit) noexcept {
  if (world == nullptr) {
    return false;
  }
  return set_joint_limits(
      *world, static_cast<physics::JointId>(jointId), minLimit, maxLimit);
}

void scripting_wake_body(World *world,
                         Entity entity) noexcept {
  if ((world == nullptr) || !world->is_alive(entity)) {
    return;
  }
  wake_body(*world, entity);
}

bool scripting_is_sleeping(World *world,
                           Entity entity) noexcept {
  if ((world == nullptr) || !world->is_alive(entity)) {
    return false;
  }
  return is_sleeping(*world, entity);
}

} // namespace

void bind_scripting_joint_services(scripting::RuntimeServices &s) noexcept {
  s.add_distance_joint = &scripting_add_distance_joint;
  s.add_hinge_joint = &scripting_add_hinge_joint;
  s.add_ball_socket_joint = &scripting_add_ball_socket_joint;
  s.add_slider_joint = &scripting_add_slider_joint;
  s.add_spring_joint = &scripting_add_spring_joint;
  s.add_fixed_joint = &scripting_add_fixed_joint;
  s.set_joint_limits = &scripting_set_joint_limits;
  s.remove_joint = &scripting_remove_joint;
  s.wake_body = &scripting_wake_body;
  s.is_sleeping = &scripting_is_sleeping;
}

} // namespace engine::runtime

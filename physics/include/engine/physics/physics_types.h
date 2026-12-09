// Declares physics types types and APIs for the Engine physics system.

#pragma once

// Convenience header for the physics module.
// Re-exports shared types from core/math into engine::physics namespace
// and adds physics-specific result types (PhysicsRaycastHit).

#include <cstddef>
#include <cstdint>

#include "engine/core/entity.h"
#include "engine/math/component_types.h"
#include "engine/math/mat4.h"

namespace engine::physics {

// Re-export shared types into engine::physics for use in physics
// headers/sources.
using engine::core::Entity;
using engine::core::kInvalidEntity;
using engine::core::kInvalidPersistentId;
using engine::core::PersistentId;
using engine::math::BodyType;
using engine::math::Collider;
using engine::math::ColliderShape;
using engine::math::RigidBody;
using engine::math::Transform;

/// Full world-space transform consumed by physics spatial queries.
///
/// The matrix is authoritative because a rotated child below a non-uniformly
/// scaled parent can contain shear that separate rotation/scale values cannot
/// represent exactly. The decomposed values are retained for body integration
/// and diagnostics.
struct PhysicsTransform final {
  math::Vec3 position = math::Vec3(0.0F, 0.0F, 0.0F);
  math::Quat rotation = math::Quat();
  math::Vec3 scale = math::Vec3(1.0F, 1.0F, 1.0F);
  math::Mat4 matrix = math::Mat4();
};

// Physics-specific result type.
struct PhysicsRaycastHit final {
  Entity entity = kInvalidEntity;
  float distance = 0.0F;
  math::Vec3 point = math::Vec3(0.0F, 0.0F, 0.0F);
  math::Vec3 normal = math::Vec3(0.0F, 0.0F, 0.0F);
};

// Runaway guards --------------------------------------------------------------
// Numeric-runaway caps shared by ingress validation and the solver; they
// exist to stop divergence, not to art-direct motion. Contact resolution
// clamps angular speed to kMaxAngularSpeed after every impulse.
// kMaxLinearSpeed is the matching linear guard (~mach 1.5, 8.3 m per fixed
// step — far above gameplay speeds while keeping broad-phase velocity
// expansion and CCD travel bounded), applied at rigid-body ingress and
// after velocity integration. kMaxInverseInertia bounds each axis of the
// inverse inertia tensor that scales lever^2 effective-mass terms and
// angular impulses (a 1 kg body of 2 cm radius is ~6e3, comfortably inside
// the bound).
constexpr float kMaxAngularSpeed = 12.0F;
constexpr float kMaxLinearSpeed = 500.0F;
constexpr float kMaxInverseInertia = 1.0e4F;

// Joints / Constraints --------------------------------------------------------
/// Opaque generation-bearing joint identifier; never use it as a slot index.
using JointId = std::uint32_t;
constexpr JointId kInvalidJointId = 0xFFFFFFFFU;

// Collision callbacks ---------------------------------------------------------
// pairs points to an array of [entityA, entityB, ...] generation-bearing
// entity pairs. pairCount is the number of pairs (not the element count).
// Full Entity values, not bare indices: dispatch runs after the World has
// returned to its mutation phase, so a handler can destroy a participant
// and a spawn can recycle its index before the next handler runs — the
// recorded generation is what keeps a delivered event pinned to the
// collider that produced it instead of the recycled replacement.
using CollisionDispatchFn = void (*)(const Entity *pairs,
                                     std::size_t pairCount) noexcept;

// Trigger overlap events ------------------------------------------------------
// pairs points to [trigger0, other0, trigger1, other1, ...]: the trigger
// collider's entity, then the non-trigger collider that began or ended
// overlapping it. entered[i] is 1 for a begin (enter) event and 0 for an
// end (exit) event. Generation-bearing for the reason CollisionDispatchFn
// gives; an exit can name an entity destroyed since the overlap began.
using TriggerDispatchFn = void (*)(const Entity *pairs,
                                   const std::uint8_t *entered,
                                   std::size_t eventCount) noexcept;

} // namespace engine::physics

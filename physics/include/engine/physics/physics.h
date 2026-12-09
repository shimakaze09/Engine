// The physics world's own operations: the step's serial set-up, the
// layer collision matrix, an entity's joints leaving with it, and
// waking what rested on a collider. Includes the payload and diagnostic
// headers, so a caller of this header sees the whole physics API.

#pragma once

#include "engine/physics/blocked_body_stats.h"
#include "engine/physics/physics_payloads.h"
#include "engine/physics/physics_types.h"

namespace engine::physics {

struct CollisionLayerMatrix;
struct PhysicsContext;
class PhysicsWorldView;

/// When the CCD snapshot is dirty (no resolve yet, or colliders/bodies
/// added since), serially publishes a conservative snapshot from live
/// state: real owners and velocities, open AABBs so gating never rejects.
/// Must run on the serial begin-step path before any physics chunk job.
void prime_ccd_snapshot(PhysicsWorldView &world) noexcept;

/// Wakes every sleeping body with a collider whose bounds, as the last
/// resolve saw them, come within a small margin of the collider `entity`'s
/// bounds, as Jolt's ActivateBodiesInAABox does when a body is removed or
/// moved. A body asleep on a support produces no contact, so nothing else
/// would tell it the support is gone: the world calls this before a
/// collider leaves (destroyed or removed) or is teleported, and what
/// rested on it falls. Nothing is scanned while no body sleeps.
void wake_bodies_near_collider(PhysicsWorldView &world, Entity entity) noexcept;
/// Retires every joint attached to an entity that is leaving the world, so
/// a joint never outlives a body: the solver would skip it, but it would
/// still count as unserializable state and block every later save.
void remove_joints_for_entity(PhysicsContext &context, Entity entity) noexcept;
/// Installs the layer collision matrix the world's pair filter applies on
/// top of every collider's own mask. The matrix must be symmetric. A
/// change wakes every body, since a body asleep on a layer it no longer
/// collides with must fall, and one asleep beside a layer it now collides
/// with must be pushed.
void set_collision_matrix(PhysicsWorldView &world,
                          const CollisionLayerMatrix &matrix) noexcept;
/// The layer collision matrix the world's pair filter applies.
const CollisionLayerMatrix &
get_collision_matrix(const PhysicsWorldView &world) noexcept;
/// Returns the scene-authored physics state — gravity and every joint — to
/// what a fresh world carries, keeping the run-tier collision and trigger
/// dispatches. Trigger overlaps and undelivered trigger events are dropped
/// without end events, since every entity they name is gone.
void reset_physics_content(PhysicsContext &context) noexcept;

} // namespace engine::physics

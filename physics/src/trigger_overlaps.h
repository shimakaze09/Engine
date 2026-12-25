// Declares how a collision step tracks which bodies are inside which
// trigger colliders: it notes the overlaps it finds, and at its end turns
// what changed since the step before into begin and end events.

#pragma once

#include "engine/physics/collider.h"
#include "engine/physics/physics_context.h"
#include "engine/physics/physics_types.h"
#include "physics_internal.h"

namespace engine::physics {

/// One side of a pair that may overlap; borrows its references. `body` is
/// null for a collider without one.
struct TriggerSide final {
  Entity entity{};
  const Collider &collider;
  const RigidBody *body = nullptr;
  const ColliderWorldGeometry &geometry;
};

/// Records one overlapping trigger pair for this step. Two triggers never
/// report each other (Box2D's sensors do not detect sensors), and neither
/// does a pair where nothing can move (Unity requires a Rigidbody, Jolt a
/// non-static body): only motion can change whether it overlaps, and level
/// geometry inside a volume would otherwise fill the set. Unlike a contact,
/// a sleeping body still counts, so it stays inside rather than leaving.
void note_trigger_overlap(ResolveScratch &scratch, const TriggerSide &a,
                          const TriggerSide &b) noexcept;

/// Turns this step's overlaps into the persistent set, appending an end
/// event for each pair that left it, then a begin event for each that
/// joined, each in set order. A step that found more overlaps than the set
/// holds changes nothing and reports nothing, so a pair is never reported
/// as leaving only because it did not fit; the next step that fits
/// reports what changed.
void commit_trigger_overlaps(PhysicsContext &context,
                             ResolveScratch &scratch) noexcept;

} // namespace engine::physics

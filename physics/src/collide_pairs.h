// Declares the narrow phase of a collision step: each pair of colliders the
// broad phase found is tested for contact and answered, one after the other.

#pragma once

#include "broad_phase.h"
#include "collision_step.h"

namespace engine::physics {

/// Tests and resolves every pair of the step in ascending order of its two
/// colliders: a pair with a trigger is only noted (trigger_overlaps.h), one
/// neither side of which can move is skipped, and any other goes to the
/// test for its two shapes (narrow_phase.h).
void collide_pairs(CollisionStep &step, const BroadPhase &broadPhase) noexcept;

} // namespace engine::physics

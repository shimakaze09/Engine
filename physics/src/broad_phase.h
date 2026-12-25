// Declares the broad phase of a collision step: a hashed grid of cells the
// colliders are put in by their bounds, which finds the few others each one
// could touch within the step.

#pragma once

#include "collision_step.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace engine::physics {

/// The step's grid. Its cells are in the step's workspace; this is what
/// finding candidates in them takes besides.
struct BroadPhase final {
  /// One for each collider, marking those found already for the current one.
  std::span<std::uint32_t> foundStamps{};
  /// How many colliders are in no cell: the workspace's overflowList has
  /// them, and isOverflow says which they are.
  std::size_t overflowCount = 0U;
};

/// Puts every collider with a valid geometry in the cells its bounds reach
/// once they are grown by its body's travel over the step, and writes that
/// travel to the workspace's expandX, expandY and expandZ. A collider that
/// reaches too many cells, or finds the node pool full, is in none and
/// overflows instead. `store` lends the stamps.
BroadPhase build_broad_phase(CollisionStep &step,
                             PhysicsShapeStore &store) noexcept;

/// The colliders with a higher index than `collider` that share a cell with
/// it, and those that overflowed, each once and in ascending order, so the
/// order pairs resolve in -- which the result depends on -- follows the
/// colliders and not the grid. For a collider that did not overflow itself.
/// Valid until the next call.
std::span<const std::uint32_t> find_candidates(CollisionStep &step,
                                               const BroadPhase &broadPhase,
                                               std::size_t collider) noexcept;

} // namespace engine::physics

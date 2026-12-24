// Reads the persistent contact manifolds a physics context keeps between
// steps, for the suites that check what the collision resolve left there.

#pragma once

#include <cstddef>

#include "engine/physics/physics_context.h"

namespace engine::tests {

/// How many contact manifolds `context` holds.
inline std::size_t
manifold_count(const engine::physics::PhysicsContext &context) noexcept {
  return (context.shapeStore != nullptr)
             ? context.shapeStore->contactManifoldCount
             : 0U;
}

/// The manifold at `index` of those `context` holds; null past the last.
inline const engine::physics::ContactManifold *
manifold_get(const engine::physics::PhysicsContext &context,
             std::size_t index) noexcept {
  return (index < manifold_count(context))
             ? &context.shapeStore->contactManifolds[index]
             : nullptr;
}

} // namespace engine::tests

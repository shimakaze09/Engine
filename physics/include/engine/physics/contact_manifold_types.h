// The persistent contact set kept for each touching collider pair, which
// the physics context stores and the solver warm-starts from. Data only:
// the functions that acquire and evict manifolds are in constraint_solver.h.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/math/vec3.h"
#include "engine/physics/physics_types.h"

namespace engine::physics {

struct ManifoldContact final {
  math::Vec3 pointOnA{};
  math::Vec3 pointOnB{};
  math::Vec3 normal{};
  float penetration = 0.0F;
  float accumulatedNormalImpulse = 0.0F;
  std::uint32_t featureId = 0U;
};

/// Persistent contact set for one collider-entity pair (4 warm-started
/// points). Keyed by full Entity (index AND generation) so a destroyed and
/// reused entity index can never inherit a stale manifold.
struct ContactManifold final {
  static constexpr std::size_t kMaxContacts = 4U;
  Entity entityA = kInvalidEntity;
  Entity entityB = kInvalidEntity;
  ManifoldContact contacts[kMaxContacts]{};
  std::size_t contactCount = 0U;
  std::uint32_t lastFrameUsed = 0U;
  // Body-space inverse inertia each endpoint carried when the originating
  // resolve ran, so the outer relaxation pass re-solves the same
  // point-relative quantity the primary resolve converged. Zero for a
  // static or non-rotating endpoint.
  math::Vec3 invInertiaA = math::Vec3(0.0F, 0.0F, 0.0F);
  math::Vec3 invInertiaB = math::Vec3(0.0F, 0.0F, 0.0F);
};

static constexpr std::size_t kMaxContactManifolds = 2048U;

/// Bucket count for the pair->manifold hash index; at most half-loaded so
/// linear probing always terminates on an empty bucket.
static constexpr std::size_t kManifoldHashBuckets = 4096U;

/// Empty sentinel for manifold hash buckets.
static constexpr std::uint32_t kManifoldSlotEmpty = 0xFFFFFFFFU;

} // namespace engine::physics

// Declares module-private helpers shared across the physics TUs: shape
// payload lookups and the tuning values used by more than one stage.

#pragma once

#include "engine/math/quat.h"
#include "engine/math/vec3.h"
#include "engine/physics/collider.h"
#include "engine/physics/physics_context.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace engine::physics {

class PhysicsWorldView;

// The one pair filter every contact path applies (resolve, triggers and
// CCD): each collider's layer must be in the other's mask, and some layer
// bit of one must collide with some layer bit of the other in the world's
// layer matrix. For single-bit layers that is exactly Unity's rule; a
// collider on several layers collides through any of them.
inline bool colliders_may_collide(const Collider &a, const Collider &b,
                                  const CollisionLayerMatrix &matrix) noexcept {
  if (((a.collisionLayer & b.collisionMask) == 0U) ||
      ((b.collisionLayer & a.collisionMask) == 0U)) {
    return false;
  }
  std::uint32_t reach = 0U;
  for (std::uint32_t bits = a.collisionLayer; bits != 0U; bits &= bits - 1U) {
    reach |= matrix.rows[static_cast<std::size_t>(std::countr_zero(bits))];
  }
  return (reach & b.collisionLayer) != 0U;
}

/// Advances a stamp generation, clearing the stamps on wrap so stale marks
/// can never read as current.
inline void begin_generation(std::uint32_t *generation, std::uint32_t *stamps,
                             std::size_t stampCount) noexcept {
  if ((generation == nullptr) || (stamps == nullptr)) {
    return;
  }

  ++(*generation);
  if (*generation != 0U) {
    return;
  }

  std::fill_n(stamps, stampCount, 0U);
  *generation = 1U;
}

// Broadphase spatial-hash shape shared by the resolve scratch below and
// the broad phase that fills it.
constexpr std::size_t kSpatialHashBuckets = 4096U;

// Linked-list node for the broadphase spatial hash grid.
struct SpatialNode final {
  std::uint32_t colliderIdx;
  std::uint32_t next;
};

// Max spatial-hash entries: each collider may touch up to 8 cells (the
// corners of its AABB).
constexpr std::size_t kMaxNodes = kMaxColliders * 8U;

// Scratch buffers for resolve_collisions (~19 MB). Heap-backed and owned
// by the PhysicsContext — never a plain thread_local array: ~19 MB
// of static TLS is carved out of every new thread's stack allocation on
// glibc, which starves threads created with small explicit stacks (Mesa's
// GL driver workers overflowed and crashed the editor on startup exactly
// that way), and per-thread heap ownership retained one block in every
// worker that ever ran the resolve job.
struct ResolveScratch final {
  std::array<ColliderWorldGeometry, kMaxColliders> geometries =
      std::array<ColliderWorldGeometry, kMaxColliders>();
  std::array<Entity, kMaxColliders> bodyOwners =
      std::array<Entity, kMaxColliders>();
  std::array<engine::math::Vec3, kMaxColliders> bodyCenters =
      std::array<engine::math::Vec3, kMaxColliders>();
  std::array<engine::math::Quat, kMaxColliders> bodyRotations =
      std::array<engine::math::Quat, kMaxColliders>();
  std::array<bool, kMaxColliders> geometryValid{};
  std::array<std::uint32_t, kSpatialHashBuckets> buckets{};
  std::array<SpatialNode, kMaxNodes> nodes =
      std::array<SpatialNode, kMaxNodes>();
  std::array<float, kMaxColliders> expandX{};
  std::array<float, kMaxColliders> expandY{};
  std::array<float, kMaxColliders> expandZ{};
  std::array<std::uint32_t, kMaxColliders> overflowList{};
  std::array<bool, kMaxColliders> isOverflow{};
  // One collider's broadphase candidates, sorted before any is tested.
  std::array<std::uint32_t, kMaxColliders> candidates{};
  // Trigger overlaps this step found, in pair-traversal order until sorted;
  // stepTriggerOverflow records a step that found more than fit.
  std::array<TriggerOverlap, kMaxTriggerOverlaps> stepTriggerOverlaps =
      std::array<TriggerOverlap, kMaxTriggerOverlaps>();
  std::size_t stepTriggerOverlapCount = 0U;
  bool stepTriggerOverflow = false;
};

/// A collider's authoritative world geometry, through its entity's
/// parent-aware physics transform (and its hull payload for a hull).
bool world_collider_geometry(const PhysicsWorldView &world, Entity entity,
                             const Collider &collider,
                             ColliderWorldGeometry *outGeometry) noexcept;

/// The world-space capsule query geometry between hemisphere centers
/// `pointA` and `pointB`, as the capsule sweep and the character move use.
bool capsule_query_geometry(const math::Vec3 &pointA, const math::Vec3 &pointB,
                            float radius,
                            ColliderWorldGeometry *outGeometry) noexcept;

/// The shared conservative-advancement sweep of a convex query geometry
/// along a unit `direction` against one target's real shape: the travel at
/// first contact, within ~2e-5 of the surface, or false when there is none
/// within `maxT` (a long grazing approach is reported as a miss).
bool sweep_convex_geometry(const ColliderWorldGeometry &query,
                           const math::Vec3 &direction, float maxT,
                           const ColliderWorldGeometry &target,
                           float *outT) noexcept;

/// True when two colliders' world geometries intersect: GJK for convex
/// shapes, bounds alone where a heightfield is involved (as the overlap
/// queries decide). Trigger overlap tracking shares the queries' test.
bool collider_geometries_overlap(const ColliderWorldGeometry &a,
                                 const ColliderWorldGeometry &b) noexcept;

/// True when a step delta is usable: finite and strictly positive. NaN
/// passes every ordering comparison and would integrate straight into
/// velocities and positions; infinities and non-positive values describe
/// no forward step at all. Every step entry point checks this before its
/// first write so a malformed delta leaves body and World state untouched.
inline bool step_delta_is_valid(float deltaSeconds) noexcept {
  return std::isfinite(deltaSeconds) && (deltaSeconds > 0.0F);
}

/// Bodies below this energy for kSleepFramesRequired frames go to sleep;
/// contacts wake a sleeper only when the other body exceeds it.
constexpr float kSleepThreshold = 0.01F;

/// Whether the body is fast enough to sweep ahead of itself over the step
/// (bilateral_advance_ccd), by the context's physics.ccd_threshold: a slower
/// one hits nothing the discrete step would miss.
bool sweeps_ahead(const PhysicsContext &context,
                  const RigidBody &body) noexcept;

/// Restitution acts only above this approach speed (m/s): slow pushing or
/// resting contacts absorb fully, shared by discrete and CCD responses.
constexpr float kRestitutionSpeedThreshold = 1.0F;

/// Sign of value, treating zero as positive.
inline float sign_or_positive(float value) noexcept {
  return (value < 0.0F) ? -1.0F : 1.0F;
}

/// Closest point on line segment AB to point P; returns the clamped [0,1]
/// parameter. Shared by narrow_phase's axis-aligned capsule paths and ccd's
/// rotation-aware capsule normals so both stay exact against the same math.
inline float
closest_point_on_segment(const math::Vec3 &a, const math::Vec3 &b,
                         const math::Vec3 &p, math::Vec3 &outClosest) noexcept {
  const math::Vec3 ab = math::sub(b, a);
  const float ab2 = math::dot(ab, ab);
  if (ab2 < 1e-12F) {
    outClosest = a;
    return 0.0F;
  }
  float t = math::dot(math::sub(p, a), ab) / ab2;
  t = std::max(0.0F, std::min(1.0F, t));
  outClosest = math::add(a, math::mul(ab, t));
  return t;
}

/// Closest points between two line segments (P0-P1 and Q0-Q1); returns the
/// squared distance between them. See closest_point_on_segment for sharing
/// rationale.
inline float
closest_point_segment_segment(const math::Vec3 &p0, const math::Vec3 &p1,
                              const math::Vec3 &q0, const math::Vec3 &q1,
                              math::Vec3 &outClosestP,
                              math::Vec3 &outClosestQ) noexcept {
  const math::Vec3 d1 = math::sub(p1, p0);
  const math::Vec3 d2 = math::sub(q1, q0);
  const math::Vec3 r = math::sub(p0, q0);
  const float a = math::dot(d1, d1);
  const float e = math::dot(d2, d2);
  const float f = math::dot(d2, r);

  float s = 0.0F;
  float t = 0.0F;

  if (a <= 1e-12F && e <= 1e-12F) {
    outClosestP = p0;
    outClosestQ = q0;
    const math::Vec3 diff = math::sub(outClosestP, outClosestQ);
    return math::dot(diff, diff);
  }

  if (a <= 1e-12F) {
    s = 0.0F;
    t = std::max(0.0F, std::min(f / e, 1.0F));
  } else {
    const float c = math::dot(d1, r);
    if (e <= 1e-12F) {
      t = 0.0F;
      s = std::max(0.0F, std::min(-c / a, 1.0F));
    } else {
      const float b = math::dot(d1, d2);
      const float denom = a * e - b * b;

      if (denom > 1e-12F) {
        s = std::max(0.0F, std::min((b * f - c * e) / denom, 1.0F));
      } else {
        s = 0.0F;
      }

      t = (b * s + f) / e;
      if (t < 0.0F) {
        t = 0.0F;
        s = std::max(0.0F, std::min(-c / a, 1.0F));
      } else if (t > 1.0F) {
        t = 1.0F;
        s = std::max(0.0F, std::min((b - c) / a, 1.0F));
      }
    }
  }

  outClosestP = math::add(p0, math::mul(d1, s));
  outClosestQ = math::add(q0, math::mul(d2, t));
  const math::Vec3 diff = math::sub(outClosestP, outClosestQ);
  return math::dot(diff, diff);
}

/// Entity's convex-hull payload slot, or nullptr when none is set.
ConvexHullData *find_hull_data(PhysicsContext &context,
                               Entity entity) noexcept;
/// Const overload of find_hull_data.
const ConvexHullData *find_hull_data(const PhysicsContext &context,
                                     Entity entity) noexcept;
/// Entity's heightfield payload slot, or nullptr when none is set.
HeightfieldData *find_heightfield_data(PhysicsContext &context,
                                       Entity entity) noexcept;
/// Const overload of find_heightfield_data.
const HeightfieldData *find_heightfield_data(const PhysicsContext &context,
                                             Entity entity) noexcept;
/// Entity's TriMesh, or nullptr when none is installed.
const TriMeshData *find_tri_mesh_data(const PhysicsContext &context,
                                      Entity entity) noexcept;

} // namespace engine::physics

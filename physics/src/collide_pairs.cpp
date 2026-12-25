// Implements the narrow phase of a collision step (collide_pairs.h).

#include "collide_pairs.h"

#include "engine/core/profiler.h"
#include "engine/math/aabb.h"
#include "engine/math/vec3.h"
#include "narrow_phase.h"
#include "trigger_overlaps.h"

#include <cstddef>
#include <cstdint>

namespace engine::physics {

namespace {

constexpr float kStaticInverseMass = 0.0F;

// The inverse mass a body answers a contact with. A sleeping body is
// static to every response path -- positional correction, speculative
// contacts and the impulse solve alike -- unless its partner is fast
// enough for record_pair_and_wake to wake it in this same response, in
// which case it answers with its real mass. The relaxation
// pass zeroes sleepers the same way; without this the primary response
// pushed a sleeper every step while it stayed marked asleep.
float effective_inverse_mass(const RigidBody *body,
                             const RigidBody *partner) noexcept {
  if (body == nullptr) {
    return kStaticInverseMass;
  }
  if (!body->sleeping) {
    return simulated_inverse_mass(*body);
  }
  const bool wokenByPartner =
      (partner != nullptr) &&
      (engine::math::length_sq(partner->velocity) > kSleepThreshold);
  return wokenByPartner ? simulated_inverse_mass(*body) : kStaticInverseMass;
}

/// Whether the pair's bounds, each grown by its body's travel over the
/// step, overlap: only then can the two touch within it. Anything else
/// would reach a narrow phase only because the grid put it in one cell.
bool may_touch(const ResolveScratch &scratch, std::size_t i,
               std::size_t j) noexcept {
  const engine::math::AABB &boundsI = scratch.geometries[i].worldAabb;
  const engine::math::AABB &boundsJ = scratch.geometries[j].worldAabb;
  const auto &expandX = scratch.expandX;
  const auto &expandY = scratch.expandY;
  const auto &expandZ = scratch.expandZ;
  return !(((boundsI.max.x + expandX[i]) < (boundsJ.min.x - expandX[j])) ||
           ((boundsJ.max.x + expandX[j]) < (boundsI.min.x - expandX[i])) ||
           ((boundsI.max.y + expandY[i]) < (boundsJ.min.y - expandY[j])) ||
           ((boundsJ.max.y + expandY[j]) < (boundsI.min.y - expandY[i])) ||
           ((boundsI.max.z + expandZ[i]) < (boundsJ.min.z - expandZ[j])) ||
           ((boundsJ.max.z + expandZ[j]) < (boundsI.min.z - expandZ[i])));
}

RigidBody *body_of(CollisionStep &step, std::size_t collider) noexcept {
  const Entity owner = step.scratch.bodyOwners[collider];
  return (owner != kInvalidEntity) ? step.world.get_rigid_body_ptr(owner)
                                   : nullptr;
}

/// Whether the collider needs the affine narrow phase: it turns with a body
/// it is not the center of, or its own transform is more than a position.
bool needs_affine_test(const CollisionStep &step,
                       std::size_t collider) noexcept {
  const ResolveScratch &scratch = step.scratch;
  const ColliderWorldGeometry &geometry = scratch.geometries[collider];
  const Entity owner = scratch.bodyOwners[collider];
  const bool compound =
      (owner != kInvalidEntity) && (owner != step.entities[collider]);
  const bool offsetBody =
      (owner != kInvalidEntity) &&
      (engine::math::length_sq(engine::math::sub(
           geometry.center, scratch.bodyCenters[collider])) > 1.0e-12F);
  return compound || offsetBody || has_non_identity_linear_transform(geometry);
}

/// Hands the pair to the test for its two shapes.
void collide_shapes(const PairContext &pair) noexcept {
  const auto either = [&pair](ColliderShape shape) noexcept {
    return (pair.colliderA.shape == shape) || (pair.colliderB.shape == shape);
  };
  const auto both = [&pair](ColliderShape shape) noexcept {
    return (pair.colliderA.shape == shape) && (pair.colliderB.shape == shape);
  };
  if (either(ColliderShape::TriMesh)) {
    narrow_phase_tri_mesh(pair);
  } else if (either(ColliderShape::Heightfield)) {
    narrow_phase_heightfield(pair);
  } else if (pair.requiresAffineNarrowPhase ||
             either(ColliderShape::ConvexHull)) {
    narrow_phase_convex_gjk(pair);
  } else if (both(ColliderShape::Capsule)) {
    narrow_phase_capsule_capsule(pair);
  } else if (either(ColliderShape::Capsule) && either(ColliderShape::Sphere)) {
    narrow_phase_capsule_sphere(pair);
  } else if (either(ColliderShape::Capsule) && either(ColliderShape::AABB)) {
    narrow_phase_capsule_aabb(pair);
  } else if (both(ColliderShape::Sphere)) {
    narrow_phase_sphere_sphere(pair);
  } else if (either(ColliderShape::AABB) && !both(ColliderShape::AABB)) {
    narrow_phase_aabb_sphere(pair);
  } else {
    narrow_phase_aabb_aabb(pair);
  }
}

/// Whether colliders `i` and `j`, both of a valid geometry, are to be tested
/// against each other at all.
bool is_candidate_pair(const CollisionStep &step, std::size_t i,
                       std::size_t j) noexcept {
  const ResolveScratch &scratch = step.scratch;
  const Entity owner = scratch.bodyOwners[i];
  const bool sameBody =
      (owner != kInvalidEntity) && (owner == scratch.bodyOwners[j]);
  return may_touch(scratch, i, j) && !sameBody &&
         colliders_may_collide(step.colliders[i], step.colliders[j],
                               step.context.collisionMatrix);
}

/// Tests the pair of solid colliders `i` and `j`, whose bodies are given, for
/// a contact and answers it.
void collide_solids(CollisionStep &step, std::size_t i, std::size_t j,
                    RigidBody *bodyA, RigidBody *bodyB) noexcept {
  const float invMassA = effective_inverse_mass(bodyA, bodyB);
  const float invMassB = effective_inverse_mass(bodyB, bodyA);
  const float invMassSum = invMassA + invMassB;
  // Neither side can move this step (static, kinematic, or asleep and
  // not disturbed by its partner), so no response exists and no event
  // is reported: Unity, Jolt and Box2D generate none between two
  // immovable colliders. Overlapping level geometry would otherwise be
  // re-recorded every step, spending the pair cap and the Lua budget
  // on events nothing can act on. A sleeper is woken only by a partner
  // fast enough to give it mass here, so skipping loses no wake.
  if (invMassSum <= 0.0F) {
    ++step.context.immovablePairsSkipped;
    return;
  }

  ++step.context.narrowPhasePairTests;
  const ResolveScratch &scratch = step.scratch;
  collide_shapes({step.world,
                  step.simToken,
                  step.context,
                  step.entities[i],
                  step.entities[j],
                  scratch.bodyOwners[i],
                  scratch.bodyOwners[j],
                  step.colliders[i],
                  step.colliders[j],
                  scratch.geometries[i],
                  scratch.geometries[j],
                  bodyA,
                  bodyB,
                  invMassA,
                  invMassB,
                  invMassSum,
                  scratch.geometries[i].center,
                  scratch.geometries[j].center,
                  scratch.bodyCenters[i],
                  scratch.bodyCenters[j],
                  scratch.bodyRotations[i],
                  scratch.bodyRotations[j],
                  needs_affine_test(step, i) || needs_affine_test(step, j),
                  step.deltaSeconds});
}

/// Tests colliders `i` and `j`, the first of a valid geometry.
void collide_pair(CollisionStep &step, std::size_t i, std::size_t j) noexcept {
  ResolveScratch &scratch = step.scratch;
  if (!scratch.geometryValid[j] || !is_candidate_pair(step, i, j)) {
    return;
  }
  RigidBody *const bodyA = body_of(step, i);
  RigidBody *const bodyB = body_of(step, j);
  const Collider &colliderA = step.colliders[i];
  const Collider &colliderB = step.colliders[j];
  // A trigger pair overlaps or not; it never reaches a contact
  // response, a collision event or the manifold cache.
  if (colliderA.isTrigger || colliderB.isTrigger) {
    note_trigger_overlap(
        scratch, {step.entities[i], colliderA, bodyA, scratch.geometries[i]},
        {step.entities[j], colliderB, bodyB, scratch.geometries[j]});
    return;
  }
  collide_solids(step, i, j, bodyA, bodyB);
}

} // namespace

void collide_pairs(CollisionStep &step, const BroadPhase &broadPhase) noexcept {
  PROFILE_SCOPE("narrow-phase");
  for (std::size_t i = 0U; i < step.colliderCount; ++i) {
    if (!step.scratch.geometryValid[i]) {
      continue;
    }
    if (step.scratch.isOverflow[i]) {
      for (std::size_t j = i + 1U; j < step.colliderCount; ++j) {
        collide_pair(step, i, j);
      }
      continue;
    }
    for (const std::uint32_t j : find_candidates(step, broadPhase, i)) {
      collide_pair(step, i, j);
    }
  }
}

} // namespace engine::physics

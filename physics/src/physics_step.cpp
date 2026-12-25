// Implements rigid-body integration for one fixed step: for dynamic
// bodies gravity, CCD sweeps with snapshot-gated candidates, positional
// advance and angular integration with light air damping; for kinematic
// bodies an exact advance by their own velocities.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include "engine/core/logging.h"
#include "engine/core/profiler.h"
#include "engine/math/quat.h"
#include "engine/math/scalar.h"
#include "engine/math/vec3.h"
#include "engine/physics/ccd.h"
#include "engine/physics/inertia.h"
#include "engine/physics/physics.h"
#include "engine/physics/physics_context.h"
#include "engine/physics/physics_world_view.h"
#include "physics_internal.h"

namespace engine::physics {

// Light air damping only: contact friction is what actually stops rotation
// on supported bodies, and a heavier value here makes falling boxes right
// themselves in visible slow motion.
constexpr float kAngularDampingPerSecond = 0.4F;

namespace {

// The transform a kinematic body reaches after deltaSeconds of its linear
// and angular velocity, undamped and unclamped: the author's motion is
// the motion.
Transform advance_kinematic(const RigidBody &body, Transform transform,
                            float deltaSeconds) noexcept {
  transform.position = engine::math::add(
      transform.position, engine::math::mul(body.velocity, deltaSeconds));
  transform.rotation = engine::math::integrate(
      transform.rotation, body.angularVelocity, deltaSeconds);
  return transform;
}

/// Bodies stepped together: the ones that sweep ahead wait for the others,
/// so that what the sweeps take is measured as one piece of work.
constexpr std::size_t kStepBlock = 256U;

/// The bodies one job steps. It borrows all it points at.
struct BodyChunk final {
  PhysicsWorldView &world;
  const PhysicsContext &context;
  const Entity *entities = nullptr;
  const Transform *readTransforms = nullptr;
  Transform *writeTransforms = nullptr;
  float deltaSeconds = 0.0F;
};

/// Gravity and the scripted acceleration, with the speed clamped to
/// kMaxLinearSpeed so no acceleration can run the velocity past what
/// broad-phase expansion and CCD travel assume.
void accelerate(const BodyChunk &chunk, RigidBody &body) noexcept {
  const engine::math::Vec3 totalAccel = engine::math::add(
      body.acceleration,
      engine::math::mul(chunk.context.gravity, body.gravityScale));
  body.velocity = engine::math::add(
      body.velocity, engine::math::mul(totalAccel, chunk.deltaSeconds));
  const float speedSq = engine::math::length_sq(body.velocity);
  if (speedSq > (kMaxLinearSpeed * kMaxLinearSpeed)) {
    body.velocity =
        engine::math::mul(body.velocity, kMaxLinearSpeed / std::sqrt(speedSq));
  }
}

/// Sweeps the colliders `entity`'s body owns, those of its children
/// included, by the ownership the last resolve published, or on the first
/// step, before there is one, by the hierarchy; the earliest impact wins.
CcdSweepResult earliest_impact(const BodyChunk &chunk, std::size_t i,
                               const RigidBody &body) noexcept {
  const PhysicsWorldView &world = chunk.world;
  const PhysicsContext &context = chunk.context;
  const Entity entity = chunk.entities[i];
  CcdSweepResult earliest{};
  const auto sweep = [&](Entity owned, const Collider &collider) noexcept {
    const CcdSweepResult candidate =
        bilateral_advance_ccd(world, owned, body, collider,
                              chunk.readTransforms[i], chunk.deltaSeconds);
    if (candidate.hit &&
        (!earliest.hit || (candidate.timeOfImpact < earliest.timeOfImpact))) {
      earliest = candidate;
    }
  };

  const Collider *const ownCollider = world.get_collider_ptr(entity);
  if (!context.ccdHasCompoundColliders && (ownCollider != nullptr)) {
    sweep(entity, *ownCollider);
    return earliest;
  }
  if ((context.shapeStore != nullptr) && (context.ccdColliderCount > 0U)) {
    const PhysicsShapeStore &store = *context.shapeStore;
    for (std::size_t c = 0U; c < context.ccdColliderCount; ++c) {
      const Collider *const owned =
          (store.ccdColliderOwners[c] == entity)
              ? world.get_collider_ptr(store.ccdColliderEntities[c])
              : nullptr;
      if (owned != nullptr) {
        sweep(store.ccdColliderEntities[c], *owned);
      }
    }
    return earliest;
  }
  const std::size_t colliderCount = world.collider_count();
  const Entity *colliderEntities = nullptr;
  const Collider *colliders = nullptr;
  if ((colliderCount > 0U) &&
      world.get_collider_range(0U, colliderCount, &colliderEntities,
                               &colliders)) {
    for (std::size_t c = 0U; c < colliderCount; ++c) {
      if (world.rigid_body_owner(colliderEntities[c]) == entity) {
        sweep(colliderEntities[c], colliders[c]);
      }
    }
  }
  return earliest;
}

/// Answers an impact in relative normal space with the pair's combined
/// restitution and inverse-mass split. Static targets take the full material
/// response; fast dynamic targets apply the symmetric share through their own
/// sweep; slow dynamic targets get a position clamp only, leaving the
/// momentum exchange to the discrete solver so one-sided writes can never
/// delete momentum.
void answer_impact(RigidBody &body, const CcdSweepResult &impact) noexcept {
  if ((impact.targetInverseMass > 0.0F) && !impact.targetRespondsInCcd) {
    return;
  }
  const engine::math::Vec3 relVel =
      engine::math::sub(body.velocity, impact.targetVelocity);
  const float approachSpeed = engine::math::dot(relVel, impact.contactNormal);
  const float invMassSum = body.inverseMass + impact.targetInverseMass;
  if (!(approachSpeed < 0.0F) || !(invMassSum > 0.0F)) {
    return;
  }
  const float restitution = (-approachSpeed > kRestitutionSpeedThreshold)
                                ? impact.combinedRestitution
                                : 0.0F;
  const float impulse = -(1.0F + restitution) * approachSpeed / invMassSum;
  body.velocity = engine::math::add(
      body.velocity,
      engine::math::mul(impact.contactNormal, impulse * body.inverseMass));
}

/// The transform a dynamic body turns to; its position is `transform`'s.
Transform turned(const BodyChunk &chunk, const RigidBody &body,
                 Transform transform) noexcept {
  if (math::has_rotational_dof(body.inverseInertia)) {
    transform.rotation = engine::math::integrate(
        transform.rotation, body.angularVelocity, chunk.deltaSeconds);
  }
  return transform;
}

/// Moves an accelerated body to the step's end, or to just before `impact`,
/// which it answers, and turns it.
void advance(const BodyChunk &chunk, std::size_t i, RigidBody &body,
             const CcdSweepResult &impact) noexcept {
  Transform updated = chunk.readTransforms[i];
  const engine::math::Vec3 displacement =
      engine::math::mul(body.velocity, chunk.deltaSeconds);
  if (impact.hit) {
    const float safeToi = std::max(0.0F, impact.timeOfImpact - 0.01F);
    updated.position = engine::math::add(
        updated.position, engine::math::mul(displacement, safeToi));
    answer_impact(body, impact);
  } else {
    updated.position = engine::math::add(updated.position, displacement);
  }

  const float angularDamping =
      math::det_exp(-kAngularDampingPerSecond * chunk.deltaSeconds);
  body.angularVelocity =
      engine::math::mul(body.angularVelocity, angularDamping);
  if (engine::math::length_sq(body.angularVelocity) < 1e-6F) {
    body.angularVelocity = engine::math::Vec3(0.0F, 0.0F, 0.0F);
  }
  chunk.writeTransforms[i] = turned(chunk, body, updated);
}

/// Steps one entity, unless its body is fast enough to sweep ahead: then
/// only its velocity is, and this is false.
bool step_unless_fast(const BodyChunk &chunk, std::size_t i) noexcept {
  const Transform &before = chunk.readTransforms[i];
  Transform &after = chunk.writeTransforms[i];
  RigidBody *const body = chunk.world.get_rigid_body_ptr(chunk.entities[i]);
  if ((body == nullptr) || body->sleeping) {
    after = before;
    return true;
  }
  if (body_type(*body) != BodyType::Dynamic) {
    // A kinematic body follows its velocities exactly: no gravity, no
    // contact ever changes them, and it sweeps nothing (what it meets
    // is resolved against it as an immovable mover). A static body has
    // no velocity, so the same advance leaves it where it is.
    after = advance_kinematic(*body, before, chunk.deltaSeconds);
    return true;
  }
  if (!(simulated_inverse_mass(*body) > 0.0F)) {
    after = turned(chunk, *body, before);
    return true;
  }
  accelerate(chunk, *body);
  if (sweeps_ahead(chunk.context, *body)) {
    return false;
  }
  advance(chunk, i, *body, CcdSweepResult{});
  return true;
}

/// Steps the entities from `first` up to `end`, at most kStepBlock of them.
/// No body reads what another wrote this step -- a sweep reads the last
/// resolve's snapshot and the read transforms -- so the order is free.
void step_block(const BodyChunk &chunk, std::size_t first,
                std::size_t end) noexcept {
  std::array<std::size_t, kStepBlock> fast{};
  std::size_t fastCount = 0U;
  for (std::size_t i = first; i < end; ++i) {
    if (!step_unless_fast(chunk, i)) {
      fast[fastCount] = i;
      ++fastCount;
    }
  }
  if (fastCount == 0U) {
    return;
  }
  PROFILE_SCOPE("ccd");
  for (std::size_t f = 0U; f < fastCount; ++f) {
    const std::size_t i = fast[f];
    // Not null: it was accelerated just now.
    RigidBody &body = *chunk.world.get_rigid_body_ptr(chunk.entities[i]);
    advance(chunk, i, body, earliest_impact(chunk, i, body));
  }
}

} // namespace

/// Integrates one dense-index chunk: gravity, then a CCD sweep over every
/// collider owned by each fast rigid-body root (compound children included),
/// then positional advance and angular integration.
bool step_physics_range(PhysicsWorldView &world, std::size_t startIndex,
                        std::size_t count, float deltaSeconds) noexcept {
  const Entity *entities = nullptr;
  const Transform *readTransforms = nullptr;
  Transform *writeTransforms = nullptr;

  if (!world.get_transform_update_range(startIndex, count, &entities,
                                        &readTransforms, &writeTransforms)) {
    return false;
  }

  if (!step_delta_is_valid(deltaSeconds)) {
    // The commit that follows a step swaps the buffers, so "unchanged"
    // means the write buffer must carry the read state forward for this
    // range; nothing else (velocities included) is touched.
    std::copy_n(readTransforms, count, writeTransforms);
    core::log_message(core::LogLevel::Error, "physics",
                      "step_physics rejected a non-finite or non-positive "
                      "delta; bodies and transforms are unchanged");
    return false;
  }

  const BodyChunk chunk{world,          world.physics_context(), entities,
                        readTransforms, writeTransforms,         deltaSeconds};
  for (std::size_t first = 0U; first < count; first += kStepBlock) {
    step_block(chunk, first, std::min(first + kStepBlock, count));
  }
  return true;
}

} // namespace engine::physics

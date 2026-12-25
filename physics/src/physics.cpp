// Implements physics behavior for the Engine physics system.

#include "engine/physics/physics.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>

#include "engine/core/logging.h"
#include "engine/core/profiler.h"
#include "engine/math/aabb.h"
#include "engine/math/quat.h"
#include "engine/math/vec3.h"
#include "engine/physics/collider.h"
#include "engine/physics/constraint_solver.h"
#include "engine/physics/physics_context.h"
#include "engine/physics/physics_payloads.h"
#include "engine/physics/physics_world_view.h"

#include "blocked_body_diagnostic.h"
#include "broad_phase.h"
#include "collide_pairs.h"
#include "collision_step.h"
#include "contact_resolution.h"
#include "joint_handle.h"
#include "physics_internal.h"
#include "trigger_overlaps.h"

namespace engine::physics {

namespace {

constexpr std::uint8_t kSleepFramesRequired = 60U;

} // namespace

/// Publishes owners, live owner velocities, the identity slot map, and
/// open AABBs (gating must never reject when no real bounds exist yet) for
/// every collider, so the first step after world creation, scene load, or
/// an Input-phase add sweeps against moving targets instead of a static
/// world. Serial-only: races with the parallel chunk jobs otherwise.
void prime_ccd_snapshot(PhysicsWorldView &world) noexcept {
  PhysicsContext &physicsCtx = world.physics_context();
  if (!physicsCtx.ccdSnapshotDirty) {
    return;
  }
  PhysicsShapeStore *store = physicsCtx.shapeStore.get();
  if (store == nullptr) {
    return;
  }

  physicsCtx.ccdColliderCount = 0U;
  physicsCtx.ccdHasCompoundColliders = false;
  const std::size_t colliderCount = world.collider_count();
  const Entity *entities = nullptr;
  const Collider *colliders = nullptr;
  if ((colliderCount > 0U) &&
      !world.get_collider_range(0U, colliderCount, &entities, &colliders)) {
    return;
  }

  constexpr float kOpenBound = 1.0e30F;
  const math::AABB openBounds{math::Vec3(-kOpenBound, -kOpenBound, -kOpenBound),
                              math::Vec3(kOpenBound, kOpenBound, kOpenBound)};
  for (std::size_t i = 0U; i < colliderCount; ++i) {
    const Entity owner = world.rigid_body_owner(entities[i]);
    store->ccdColliderEntities[i] = entities[i];
    store->ccdColliderOwners[i] = owner;
    store->ccdColliderAabbs[i] = openBounds;
    const RigidBody *ownerBody = (owner != kInvalidEntity)
                                     ? world.get_rigid_body_ptr(owner)
                                     : nullptr;
    store->ccdColliderVelocities[i] =
        (ownerBody != nullptr) ? ownerBody->velocity
                               : math::Vec3(0.0F, 0.0F, 0.0F);
    if (entities[i].index < store->ccdSlotByEntityIndex.size()) {
      store->ccdSlotByEntityIndex[entities[i].index] =
          static_cast<std::uint32_t>(i);
    }
    if ((owner != kInvalidEntity) && (owner != entities[i])) {
      physicsCtx.ccdHasCompoundColliders = true;
    }
  }
  physicsCtx.ccdColliderCount = colliderCount;
  physicsCtx.ccdSnapshotDirty = false;
}

namespace {

/// Starts the step's counts over, and the generation its pairs are recorded
/// under.
void reset_step_counts(PhysicsContext &context) noexcept {
  context.collisionPairCount = 0U;
  context.collisionPairDropCount = 0U;
  context.narrowPhasePairTests = 0U;
  context.immovablePairsSkipped = 0U;
  ++context.solverFrameNumber;
  begin_generation(&context.pairHashGeneration, context.pairHashStamps.data(),
                   context.pairHashStamps.size());
}

/// The workspace is context-owned -- allocated once per physics
/// context on its first resolve (never per step, never per thread) and
/// freed with the World. Null, and logged, when there is no memory for it.
ResolveScratch *step_scratch(PhysicsContext &context) noexcept {
  if (context.resolveScratch == nullptr) {
    context.resolveScratch.reset(new (std::nothrow) ResolveScratch());
  }
  ResolveScratch *const scratch = context.resolveScratch.get();
  if (scratch == nullptr) {
    core::log_message(core::LogLevel::Error, "physics",
                      "resolve_collisions scratch allocation failed");
    return nullptr;
  }
  scratch->stepTriggerOverlapCount = 0U;
  scratch->stepTriggerOverflow = false;
  return scratch;
}

/// Writes collider `i`'s world geometry and the body it moves with to the
/// step's workspace; geometryValid says whether it has one.
void place_collider(CollisionStep &step, std::size_t i) noexcept {
  ResolveScratch &scratch = step.scratch;
  const Entity entity = step.entities[i];
  scratch.bodyOwners[i] = kInvalidEntity;
  scratch.bodyCenters[i] = engine::math::Vec3(0.0F, 0.0F, 0.0F);
  scratch.bodyRotations[i] = engine::math::Quat();
  PhysicsTransform entityTransform{};
  scratch.geometryValid[i] =
      step.world.get_simulation_physics_transform(entity, step.simToken,
                                                  &entityTransform) &&
      make_installed_collider_geometry(step.context, entity, step.colliders[i],
                                       entityTransform.matrix,
                                       &scratch.geometries[i]);
  if (!scratch.geometryValid[i]) {
    return;
  }
  const Entity owner = step.world.rigid_body_owner(entity, step.simToken);
  if (owner == kInvalidEntity) {
    scratch.bodyCenters[i] = scratch.geometries[i].center;
    return;
  }
  PhysicsTransform bodyTransform{};
  if (!step.world.get_simulation_physics_transform(owner, step.simToken,
                                                   &bodyTransform)) {
    scratch.geometryValid[i] = false;
    return;
  }
  scratch.bodyOwners[i] = owner;
  scratch.bodyCenters[i] = bodyTransform.position;
  scratch.bodyRotations[i] = engine::math::normalize(bodyTransform.rotation);
}

/// Publishes the placed colliders to the next step's CCD: whose they are,
/// their bounds, and the slot each entity's is in, which keeps its lookups
/// identity-based across sparse-set reorders.
void publish_ccd_colliders(const CollisionStep &step) noexcept {
  PhysicsContext &context = step.context;
  context.ccdColliderCount = 0U;
  context.ccdHasCompoundColliders = false;
  if (context.shapeStore == nullptr) {
    return;
  }
  PhysicsShapeStore &store = *context.shapeStore;
  const ResolveScratch &scratch = step.scratch;
  context.ccdColliderCount = step.colliderCount;
  for (std::size_t i = 0U; i < step.colliderCount; ++i) {
    const Entity entity = step.entities[i];
    const Entity owner = scratch.bodyOwners[i];
    store.ccdColliderEntities[i] = entity;
    store.ccdColliderOwners[i] = owner;
    // An invalid geometry's slot holds whatever an earlier step left there,
    // which must not be published.
    store.ccdColliderAabbs[i] = scratch.geometryValid[i]
                                    ? scratch.geometries[i].worldAabb
                                    : math::AABB{};
    if (entity.index < store.ccdSlotByEntityIndex.size()) {
      store.ccdSlotByEntityIndex[entity.index] = static_cast<std::uint32_t>(i);
    }
    if ((owner != kInvalidEntity) && (owner != entity)) {
      context.ccdHasCompoundColliders = true;
    }
  }
}

/// Places every collider for this step's tests and the next step's sweeps.
void place_colliders(CollisionStep &step) noexcept {
  PROFILE_SCOPE("place-colliders");
  for (std::size_t i = 0U; i < step.colliderCount; ++i) {
    place_collider(step, i);
  }
  publish_ccd_colliders(step);
}

/// Finds and answers the step's contacts; true when some colliders did not
/// fit the broad phase's grid. Without a shape store there is nothing to
/// tell a pair's second discovery by, so no pair is tested (as the CCD
/// snapshot is not published then).
bool find_contacts(CollisionStep &step) noexcept {
  if ((step.colliderCount < 2U) || (step.context.shapeStore == nullptr)) {
    return false;
  }
  const BroadPhase broadPhase =
      build_broad_phase(step, *step.context.shapeStore);
  collide_pairs(step, broadPhase);
  return broadPhase.overflowCount > 0U;
}

/// Says once an episode that colliders overflowed the broad phase's grid.
void report_broad_phase_overflow(PhysicsContext &context,
                                 bool overflowed) noexcept {
  if (overflowed && !context.broadphaseOverflowActive) {
    ++context.broadphaseOverflowEpisodes;
    core::log_message(core::LogLevel::Warning, "physics",
                      "broad-phase cell budget exceeded; overflowed "
                      "colliders fall back to exhaustive pair tests");
  }
  context.broadphaseOverflowActive = overflowed;
}

/// Appends this step's kept pairs to the frame buffer in step order.
void append_frame_pairs(PhysicsContext &context) noexcept {
  std::uint32_t droppedHere = 0U;
  for (std::size_t i = 0U; i < context.collisionPairCount; ++i) {
    if (context.frameCollisionPairCount >=
        (kMaxCollisionPairs * kMaxCollisionFrameSteps)) {
      ++droppedHere;
      continue;
    }
    const std::size_t dst = context.frameCollisionPairCount * 2U;
    context.frameCollisionPairData[dst] = context.collisionPairData[i * 2U];
    context.frameCollisionPairData[dst + 1U] =
        context.collisionPairData[(i * 2U) + 1U];
    ++context.frameCollisionPairCount;
  }
  context.frameCollisionPairDropCount +=
      context.collisionPairDropCount + droppedHere;

  const bool overflowed =
      (context.collisionPairDropCount > 0U) || (droppedHere > 0U);
  if (overflowed && !context.collisionPairOverflowActive) {
    ++context.collisionPairOverflowEpisodes;
    core::log_message(core::LogLevel::Warning, "physics",
                      "collision pair buffer full; contacts past "
                      "kMaxCollisionPairs report no callbacks this episode");
  }
  context.collisionPairOverflowActive = overflowed;
}

/// Counts a frame of rest for an awake body, or starts the count over;
/// enough of them in a row put it to sleep.
void settle_body(RigidBody &body) noexcept {
  const float energy = engine::math::length_sq(body.velocity) +
                       engine::math::length_sq(body.angularVelocity);
  if (!(energy < kSleepThreshold)) {
    body.sleepFrameCount = 0U;
    return;
  }
  if (body.sleepFrameCount < kSleepFramesRequired) {
    ++body.sleepFrameCount;
    return;
  }
  body.sleeping = true;
  body.velocity = engine::math::Vec3(0.0F, 0.0F, 0.0F);
  body.angularVelocity = engine::math::Vec3(0.0F, 0.0F, 0.0F);
}

/// Puts the bodies at rest to sleep and counts the sleepers; false when the
/// World does not give its bodies out.
bool settle_bodies(PhysicsWorldView &world, PhysicsContext &context) noexcept {
  PROFILE_SCOPE("settle-bodies");
  const std::size_t bodyCount = world.rigid_body_count();
  const Entity *entities = nullptr;
  RigidBody *bodies = nullptr;
  if ((bodyCount > 0U) &&
      !world.get_rigid_body_range(0U, bodyCount, &entities, &bodies)) {
    return false;
  }
  std::size_t sleepingCount = 0U;
  for (std::size_t i = 0U; i < bodyCount; ++i) {
    RigidBody &body = bodies[i];
    if (!body.sleeping && (simulated_inverse_mass(body) > 0.0F)) {
      settle_body(body);
    }
    sleepingCount += body.sleeping ? 1U : 0U;
  }
  context.sleepingBodyCount = sleepingCount;
  return true;
}

/// Captures owner velocities into the CCD snapshot, LAST: the next step's CCD
/// consumes them instead of live RigidBody reads (which race with parallel
/// chunk integration), so they must include this step's solver impulses.
void publish_ccd_velocities(CollisionStep &step) noexcept {
  if (step.context.shapeStore == nullptr) {
    return;
  }
  PhysicsShapeStore &store = *step.context.shapeStore;
  for (std::size_t i = 0U; i < step.colliderCount; ++i) {
    const Entity owner = step.scratch.bodyOwners[i];
    const RigidBody *const body = (owner != kInvalidEntity)
                                      ? step.world.get_rigid_body_ptr(owner)
                                      : nullptr;
    store.ccdColliderVelocities[i] =
        (body != nullptr) ? body->velocity : math::Vec3(0.0F, 0.0F, 0.0F);
  }
  step.context.ccdSnapshotDirty = false;
}

} // namespace

/// The stages of one step, in order: every collider is placed in the world,
/// serially and in dense order (the only simulation stage allowed to
/// compose child transforms from the write buffer), and published for the
/// next step's CCD; the broad phase finds the pairs that may touch, and the
/// narrow phase answers each; trigger overlaps and contact pairs become the
/// events scripts hear of; the contacts are relaxed and the joints solved;
/// and bodies below the energy threshold long enough are put to sleep.
bool resolve_collisions(PhysicsWorldView &world, float deltaSeconds) noexcept {
  const auto simToken = world.simulation_access_token();
  PhysicsContext &context = world.physics_context();
  if (!step_delta_is_valid(deltaSeconds)) {
    core::log_message(core::LogLevel::Error, "physics",
                      "resolve_collisions rejected a non-finite or "
                      "non-positive delta; bodies and contacts are unchanged");
    return false;
  }
  reset_step_counts(context);

  const std::size_t colliderCount = world.collider_count();
  const Entity *entities = nullptr;
  const Collider *colliders = nullptr;
  if ((colliderCount > 0U) &&
      !world.get_collider_range(0U, colliderCount, &entities, &colliders)) {
    return false;
  }
  ResolveScratch *const scratch = step_scratch(context);
  if (scratch == nullptr) {
    return false;
  }
  capture_blocked_body_commands(world);

  CollisionStep step{world,    simToken,  context,       *scratch,
                     entities, colliders, colliderCount, deltaSeconds};
  place_colliders(step);
  report_broad_phase_overflow(context, find_contacts(step));
  commit_trigger_overlaps(context, *scratch);
  append_frame_pairs(context);

  // Extra outer passes over this frame's cached contacts:
  // propagates corrections through contact chains (stacks) within this step
  // instead of leaving convergence to accumulate one frame at a time via
  // warm start alone. Runs before joints solve, mirroring the primary
  // resolve's contacts-then-joints order.
  relax_cached_contacts(world, simToken, context);
  solve_constraints(world, deltaSeconds);

  if (!settle_bodies(world, context)) {
    return false;
  }
  publish_ccd_velocities(step);

  // Manifolds no pair touched this resolve hold contacts that no longer
  // exist; drop them so warm starts never replay a vanished contact.
  manifold_evict_stale(context, context.solverFrameNumber);
  report_blocked_bodies(world, deltaSeconds);
  return true;
}

/// Sets the requested value for gravity.
void set_gravity(PhysicsWorldView &world, float x, float y, float z) noexcept {
  const engine::math::Vec3 gravity(x, y, z);
  engine::math::Vec3 &current = world.physics_context().gravity;
  const bool changed = (current.x != gravity.x) || (current.y != gravity.y) ||
                       (current.z != gravity.z);
  current = gravity;
  if (!changed) {
    return;
  }
  // A sleeping body skips gravity, so a body asleep under the old pull
  // would hang under the new one; every body wakes to feel it.
  const std::size_t count = world.rigid_body_count();
  const Entity *entities = nullptr;
  RigidBody *bodies = nullptr;
  if ((count == 0U) ||
      !world.get_rigid_body_range(0U, count, &entities, &bodies)) {
    return;
  }
  for (std::size_t i = 0U; i < count; ++i) {
    bodies[i].sleeping = false;
    bodies[i].sleepFrameCount = 0U;
  }
}

engine::math::Vec3 get_gravity(const PhysicsWorldView &world) noexcept {
  return world.physics_context().gravity;
}

void set_collision_matrix(PhysicsWorldView &world,
                          const CollisionLayerMatrix &matrix) noexcept {
  CollisionLayerMatrix &current = world.physics_context().collisionMatrix;
  if (current.rows == matrix.rows) {
    return;
  }
  current = matrix;
  // A sleeping body produces no contact, so one asleep on a layer it no
  // longer collides with would hang there; every body wakes to re-test.
  const std::size_t count = world.rigid_body_count();
  const Entity *entities = nullptr;
  RigidBody *bodies = nullptr;
  if ((count == 0U) ||
      !world.get_rigid_body_range(0U, count, &entities, &bodies)) {
    return;
  }
  for (std::size_t i = 0U; i < count; ++i) {
    bodies[i].sleeping = false;
    bodies[i].sleepFrameCount = 0U;
  }
}

const CollisionLayerMatrix &
get_collision_matrix(const PhysicsWorldView &world) noexcept {
  return world.physics_context().collisionMatrix;
}

/// Sets the requested value for collision dispatch.
void set_collision_dispatch(PhysicsWorldView &world,
                            CollisionDispatchFn fn) noexcept {
  world.physics_context().collisionDispatch = fn;
}

/// Sets the requested value for trigger dispatch.
void set_trigger_dispatch(PhysicsWorldView &world,
                          TriggerDispatchFn fn) noexcept {
  world.physics_context().triggerDispatch = fn;
}

// Drains the frame-accumulated pairs so every catch-up step's callbacks
// reach the dispatch in step order once per rendered frame: collisions
// first, then trigger begin and end events.
void dispatch_collision_callbacks(PhysicsWorldView &world) noexcept {
  PhysicsContext &ctx = world.physics_context();
  if ((ctx.collisionDispatch != nullptr) &&
      (ctx.frameCollisionPairCount > 0U)) {
    ctx.collisionDispatch(ctx.frameCollisionPairData.data(),
                          ctx.frameCollisionPairCount);
  }
  ctx.frameCollisionPairCount = 0U;
  ctx.frameCollisionPairDropCount = 0U;
  ctx.collisionPairCount = 0U;

  PhysicsShapeStore *const store = ctx.shapeStore.get();
  if (store == nullptr) {
    return;
  }
  if ((ctx.triggerDispatch != nullptr) &&
      (store->frameTriggerEventCount > 0U)) {
    ctx.triggerDispatch(store->frameTriggerEventPairs.data(),
                        store->frameTriggerEventEntered.data(),
                        store->frameTriggerEventCount);
  }
  store->frameTriggerEventCount = 0U;
  ctx.triggerEventBufferFullReported = false;
}

JointId add_distance_joint(PhysicsWorldView &world, Entity entityA,
                           Entity entityB, float distance) noexcept {
  Transform transformA{};
  Transform transformB{};
  if (!std::isfinite(distance) || (distance < 0.0F) ||
      (entityA == kInvalidEntity) || (entityB == kInvalidEntity) ||
      (entityA == entityB) || !world.get_transform(entityA, &transformA) ||
      !world.get_transform(entityB, &transformB)) {
    core::log_message(core::LogLevel::Error, "physics",
                      "invalid distance joint endpoints or distance");
    return kInvalidJointId;
  }

  PhysicsJointSlot *joint = nullptr;
  PhysicsContext &context = world.physics_context();
  const JointId id = claim_joint_slot(context, &joint);
  if ((id == kInvalidJointId) || (joint == nullptr)) {
    core::log_message(core::LogLevel::Error, "physics", "joint table full");
    return kInvalidJointId;
  }

  joint->entityA = entityA;
  joint->entityB = entityB;
  joint->type = JointType::Distance;
  joint->distance = distance;
  joint->active = true;
  joint->accumulatedImpulse = 0.0F;
  return id;
}

bool remove_joint(PhysicsWorldView &world, JointId id) noexcept {
  PhysicsContext &context = world.physics_context();
  std::size_t slotIndex = 0U;
  PhysicsJointSlot *joint = find_joint_slot(context, id, &slotIndex);
  if (joint == nullptr) {
    return false;
  }

  retire_joint_slot(*joint);
  // find_joint_slot only returns non-null when shapeStore is live, so the
  // store lookup here cannot fail.
  PhysicsShapeStore *store = context.shapeStore.get();
  auto &joints = store->joints;
  while ((context.jointCount > 0U) && !joints[context.jointCount - 1U].active) {
    --context.jointCount;
  }
  return true;
}

void remove_joints_for_entity(PhysicsContext &context, Entity entity) noexcept {
  PhysicsShapeStore *store = context.shapeStore.get();
  if ((store == nullptr) || (context.jointCount == 0U)) {
    return;
  }
  auto &joints = store->joints;
  for (std::size_t i = 0U; i < context.jointCount; ++i) {
    PhysicsJointSlot &joint = joints[i];
    if (joint.active &&
        ((joint.entityA == entity) || (joint.entityB == entity))) {
      retire_joint_slot(joint);
    }
  }
  while ((context.jointCount > 0U) && !joints[context.jointCount - 1U].active) {
    --context.jointCount;
  }
}

void reset_physics_content(PhysicsContext &context) noexcept {
  context.gravity = kDefaultGravity;
  PhysicsShapeStore *store = context.shapeStore.get();
  if (store != nullptr) {
    // Every entity is gone, as in a fresh world: nothing overlaps, and no
    // end event is owed for a scene that no longer exists.
    store->triggerOverlapCount = 0U;
    store->frameTriggerEventCount = 0U;
    // Retire rather than clear so a JointId held across the reset stays
    // stale instead of resolving to a joint the next scene creates.
    for (std::size_t i = 0U; i < context.jointCount; ++i) {
      if (store->joints[i].active) {
        retire_joint_slot(store->joints[i]);
      }
    }
  }
  context.jointCount = 0U;
}

void wake_bodies_near_collider(PhysicsWorldView &world,
                               Entity entity) noexcept {
  // Resting contacts sit within a few millimetres; a margin a size larger
  // still only wakes neighbours, which is always safe.
  constexpr float kWakeMargin = 0.1F;
  PhysicsContext &context = world.physics_context();
  PhysicsShapeStore *store = context.shapeStore.get();
  if ((store == nullptr) || (context.sleepingBodyCount == 0U) ||
      (entity.index >= store->ccdSlotByEntityIndex.size())) {
    return;
  }
  const std::size_t count = context.ccdColliderCount;
  const std::uint32_t slot = store->ccdSlotByEntityIndex[entity.index];
  if ((slot >= count) || (store->ccdColliderEntities[slot] != entity)) {
    return;
  }
  math::AABB near = store->ccdColliderAabbs[slot];
  near.min =
      math::sub(near.min, math::Vec3(kWakeMargin, kWakeMargin, kWakeMargin));
  near.max =
      math::add(near.max, math::Vec3(kWakeMargin, kWakeMargin, kWakeMargin));
  const Entity self = store->ccdColliderOwners[slot];
  for (std::size_t i = 0U; i < count; ++i) {
    const Entity owner = store->ccdColliderOwners[i];
    if ((i == slot) || (owner == kInvalidEntity) || (owner == self) ||
        !math::aabb_intersects(near, store->ccdColliderAabbs[i])) {
      continue;
    }
    RigidBody *body = world.get_rigid_body_ptr(owner);
    if ((body != nullptr) && body->sleeping) {
      body->sleeping = false;
      body->sleepFrameCount = 0U;
    }
  }
}

void wake_body(PhysicsWorldView &world, Entity entity) noexcept {
  RigidBody *body = world.get_rigid_body_ptr(entity);
  if (body != nullptr) {
    body->sleeping = false;
    body->sleepFrameCount = 0U;
  }
}

/// Returns whether is sleeping.
bool is_sleeping(const PhysicsWorldView &world, Entity entity) noexcept {
  RigidBody rb{};
  if (!world.get_rigid_body(entity, &rb)) {
    return false;
  }
  return rb.sleeping;
}

} // namespace engine::physics
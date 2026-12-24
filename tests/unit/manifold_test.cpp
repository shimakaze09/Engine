// Verifies the contacts the collision resolve keeps and the cache it keeps
// them in. Through resolve_collisions: a resting box's four corners, the four
// contacts left of a face that clips to eight points, and the match that lets
// a contact start from the impulse solved for it a step before. On the cache
// itself: eviction, reset, and the issue #110 world-scoping and
// entity-generation safety contracts.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <new>

#include "../contact_manifolds.h"
#include "../physics_step.h"

#include "engine/math/quat.h"
#include "engine/math/vec3.h"
#include "engine/physics/constraint_solver.h"
#include "engine/physics/physics_context.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/world.h"

namespace {

namespace math = engine::math;
namespace physics = engine::physics;
namespace runtime = engine::runtime;

// Heap-construct like production Worlds do (issue #129 shrank
// PhysicsContext off the Windows stack-overflow trap, but stack-heavy
// fixtures stay heap-backed on principle).
[[nodiscard]] std::unique_ptr<physics::PhysicsContext> make_ctx() noexcept {
  return std::unique_ptr<physics::PhysicsContext>(
      new (std::nothrow) physics::PhysicsContext{});
}

physics::Entity make_entity(std::uint32_t index,
                            std::uint32_t generation) noexcept {
  physics::Entity entity{};
  entity.index = index;
  entity.generation = generation;
  return entity;
}

/// A world ready to be filled; null when one could not be allocated.
std::unique_ptr<runtime::World> make_world() noexcept {
  std::unique_ptr<runtime::World> world(new (std::nothrow) runtime::World());
  if (world != nullptr) {
    world->end_frame_phase();
  }
  return world;
}

/// Adds a box collider; an inverse mass of 0 makes it immovable.
physics::Entity add_box(runtime::World &world, const math::Vec3 &halfExtents,
                        const math::Vec3 &position, const math::Quat &rotation,
                        float inverseMass) noexcept {
  const physics::Entity box = world.create_entity();
  runtime::Transform transform{};
  transform.position = position;
  transform.rotation = rotation;
  runtime::Collider collider{};
  collider.halfExtents = halfExtents;
  runtime::RigidBody body{};
  body.inverseMass = inverseMass;
  const bool added = world.add_transform(box, transform) &&
                     world.add_collider(box, collider) &&
                     world.add_rigid_body(box, body);
  return added ? box : physics::kInvalidEntity;
}

/// Runs one fixed step of `world`; without the integration when `integrate`
/// is false, so that its bodies are resolved where they were put.
void run_step(runtime::World &world, bool integrate) noexcept {
  world.begin_update_phase();
  if (integrate) {
    engine::tests::step_physics(world, 1.0F / 60.0F);
  }
  runtime::resolve_collisions(world);
  world.commit_update_phase();
  world.begin_render_prep_phase();
  world.end_frame_phase();
}

/// The contacts the cache holds for `a` and `b`, in either order; null when
/// it holds none.
const physics::ContactManifold *
manifold_between(const physics::PhysicsContext &ctx, physics::Entity a,
                 physics::Entity b) noexcept {
  for (std::size_t i = 0U; i < engine::tests::manifold_count(ctx); ++i) {
    const physics::ContactManifold *m = engine::tests::manifold_get(ctx, i);
    if ((m != nullptr) && (((m->entityA == a) && (m->entityB == b)) ||
                           ((m->entityA == b) && (m->entityB == a)))) {
      return m;
    }
  }
  return nullptr;
}

// Test: a box on a wider floor touches it at the four corners of its face,
// each of them once.
int test_manifold_add_and_fill() noexcept {
  const auto world = make_world();
  if (world == nullptr) {
    return 90;
  }
  const physics::Entity floor =
      add_box(*world, math::Vec3(10.0F, 0.5F, 10.0F),
              math::Vec3(0.0F, 0.0F, 0.0F), math::Quat(), 0.0F);
  const physics::Entity box =
      add_box(*world, math::Vec3(0.5F, 0.5F, 0.5F),
              math::Vec3(0.0F, 0.99F, 0.0F), math::Quat(), 1.0F);
  run_step(*world, /*integrate=*/false);

  const physics::PhysicsContext &ctx = world->physics_context();
  if (engine::tests::manifold_count(ctx) != 1U) {
    std::printf("FAIL add_and_fill: manifold_count=%zu (expected 1)\n",
                engine::tests::manifold_count(ctx));
    return 1;
  }
  const physics::ContactManifold *m = manifold_between(ctx, floor, box);
  if (m == nullptr) {
    return 2;
  }
  if (m->contactCount != physics::ContactManifold::kMaxContacts) {
    std::printf("FAIL add_and_fill: contactCount=%zu (expected %zu)\n",
                m->contactCount, physics::ContactManifold::kMaxContacts);
    return 3;
  }
  for (const float x : {-0.5F, 0.5F}) {
    for (const float z : {-0.5F, 0.5F}) {
      std::size_t here = 0U;
      for (std::size_t c = 0U; c < m->contactCount; ++c) {
        const math::Vec3 &point = m->contacts[c].pointOnA;
        // The corners are a unit apart and exact in binary; the clip's own
        // arithmetic is the only rounding.
        here += ((std::fabs(point.x - x) < 1.0e-5F) &&
                 (std::fabs(point.z - z) < 1.0e-5F))
                    ? 1U
                    : 0U;
      }
      if (here != 1U) {
        std::printf("FAIL add_and_fill: %zu contacts at (%.1f, %.1f)\n", here,
                    static_cast<double>(x), static_cast<double>(z));
        return 4;
      }
    }
  }
  return 0;
}

/// The area the four contacts of `m` span: half the cross product of the
/// quadrilateral's diagonals, which of the three ways to pair four points is
/// the one with the largest.
float contact_area(const physics::ContactManifold &m) noexcept {
  const auto cross_of = [&m](std::size_t a, std::size_t b, std::size_t c,
                             std::size_t d) noexcept {
    return 0.5F *
           math::length(math::cross(
               math::sub(m.contacts[b].pointOnA, m.contacts[a].pointOnA),
               math::sub(m.contacts[d].pointOnA, m.contacts[c].pointOnA)));
  };
  return std::max({cross_of(0U, 1U, 2U, 3U), cross_of(0U, 2U, 1U, 3U),
                   cross_of(0U, 3U, 1U, 2U)});
}

// Test: two equal square faces turned 45 degrees against each other overlap in
// an octagon. Of its eight corners the contact keeps kMaxContacts: the deepest,
// and with it as much of the face as four corners can span.
int test_manifold_overflow_reduces() noexcept {
  const auto world = make_world();
  if (world == nullptr) {
    return 90;
  }
  // The upper box also leans towards one corner of the octagon, whose corners
  // lie half a side (0.5) from the middle one way and 0.5 * tan(22.5 degrees)
  // the other, so that corner is 3 mm deeper than the two next to it.
  constexpr float kPi = 3.14159265F;
  constexpr float kAcross = 0.20710678F;
  constexpr float kLean = 0.02F;
  constexpr float kHeight = 0.98F;
  const float reach = std::sqrt((0.5F * 0.5F) + (kAcross * kAcross));
  const math::Vec3 towards(0.5F / reach, 0.0F, kAcross / reach);
  const math::Quat rotation = math::mul(
      math::from_axis_angle(math::Vec3(towards.z, 0.0F, -towards.x), kLean),
      math::from_axis_angle(math::Vec3(0.0F, 1.0F, 0.0F), kPi / 4.0F));
  const math::Vec3 half(0.5F, 0.5F, 0.5F);
  const physics::Entity lower =
      add_box(*world, half, math::Vec3(0.0F, 0.0F, 0.0F), math::Quat(), 0.0F);
  const physics::Entity upper =
      add_box(*world, half, math::Vec3(0.0F, kHeight, 0.0F), rotation, 1.0F);
  run_step(*world, /*integrate=*/false);

  const physics::ContactManifold *m =
      manifold_between(world->physics_context(), lower, upper);
  if (m == nullptr) {
    return 1;
  }
  if (m->contactCount != physics::ContactManifold::kMaxContacts) {
    std::printf("FAIL overflow_reduces: contactCount=%zu (expected %zu)\n",
                m->contactCount, physics::ContactManifold::kMaxContacts);
    return 2;
  }

  // The upper box's lower face at `reach` towards the deepest corner, and how
  // far that is below the lower box's top. Leaning moves a corner by 13 mm at
  // most, which over a slope of 0.02 is less than 0.3 mm: within the
  // tolerance, itself a sixth of what sets the corner apart.
  const float faceHeight =
      kHeight - ((0.5F + (reach * std::sin(kLean))) / std::cos(kLean));
  const float deepest = 0.5F - faceHeight;
  float kept = 0.0F;
  for (std::size_t c = 0U; c < m->contactCount; ++c) {
    kept = std::max(kept, m->contacts[c].penetration);
  }
  if (std::fabs(kept - deepest) > 5.0e-4F) {
    std::printf("FAIL overflow_reduces: deepest kept %.5f (expected %.5f)\n",
                static_cast<double>(kept), static_cast<double>(deepest));
    return 3;
  }

  // Every other corner of a regular octagon makes the square that is the most
  // four of them span. Those 13 mm are less than a fortieth of a corner's
  // distance from the middle, so they change the area by less than a
  // twentieth; any other four corners span at least an eighth less.
  const float most = 2.0F * reach * reach;
  const float area = contact_area(*m);
  if (std::fabs(area - most) > 0.05F * most) {
    std::printf("FAIL overflow_reduces: the contacts span %.4f of %.4f\n",
                static_cast<double>(area), static_cast<double>(most));
    return 4;
  }
  return 0;
}

// Test: evict_stale removes manifolds not used in current frame.
int test_manifold_evict_stale() noexcept {
  auto ctxPtr = make_ctx();
  if (ctxPtr == nullptr) {
    return 90;
  }
  physics::PhysicsContext &ctx = *ctxPtr;

  const physics::Entity kept = make_entity(3U, 1U);
  if ((physics::manifold_acquire(ctx, make_entity(1U, 1U), make_entity(2U, 1U),
                                 /*frameNumber=*/5U) == nullptr) ||
      (physics::manifold_acquire(ctx, kept, make_entity(4U, 1U),
                                 /*frameNumber=*/6U) == nullptr)) {
    return 91;
  }

  if (engine::tests::manifold_count(ctx) != 2U) {
    return 1;
  }

  // Evict manifolds last used before frame 6.
  physics::manifold_evict_stale(ctx, 6U);

  if (engine::tests::manifold_count(ctx) != 1U) {
    std::printf("FAIL evict_stale: count=%zu (expected 1)\n",
                engine::tests::manifold_count(ctx));
    return 2;
  }
  return (engine::tests::manifold_get(ctx, 0U)->entityA == kept) ? 0 : 3;
}

/// Gives all of what the cache's contacts between the box `m` holds and the
/// floor carry to the two on one diagonal through `centreX`: as good a
/// balance of the box's weight as any, and one a solve from nothing does not
/// arrive at. Returns the whole, or 0 when there is no such cache entry.
float put_weight_on_a_diagonal(physics::PhysicsContext &ctx,
                               const physics::ContactManifold &m,
                               float centreX) noexcept {
  physics::ContactManifold *cached = physics::manifold_acquire(
      ctx, m.entityA, m.entityB, ctx.solverFrameNumber);
  if (cached == nullptr) {
    return 0.0F;
  }
  float whole = 0.0F;
  for (std::size_t c = 0U; c < cached->contactCount; ++c) {
    whole += cached->contacts[c].accumulatedNormalImpulse;
  }
  for (std::size_t c = 0U; c < cached->contactCount; ++c) {
    physics::ManifoldContact &contact = cached->contacts[c];
    const bool onDiagonal =
        (contact.pointOnA.x > centreX) == (contact.pointOnA.z > 0.0F);
    contact.accumulatedNormalImpulse = onDiagonal ? (0.5F * whole) : 0.0F;
  }
  return whole;
}

/// What the contacts off that diagonal carry.
float weight_off_the_diagonal(const physics::ContactManifold &m,
                              float centreX) noexcept {
  float off = 0.0F;
  for (std::size_t c = 0U; c < m.contactCount; ++c) {
    const physics::ManifoldContact &contact = m.contacts[c];
    if ((contact.pointOnA.x > centreX) != (contact.pointOnA.z > 0.0F)) {
      off += contact.accumulatedNormalImpulse;
    }
  }
  return off;
}

// Test: a contact found again within a tenth of a unit of where it was starts
// from the impulse solved for it a step before, and one further off starts
// from nothing.
int test_manifold_contact_match() noexcept {
  struct Move final {
    float by;
    bool matched;
  };
  for (const Move move :
       {Move{0.0F, true}, Move{0.05F, true}, Move{0.3F, false}}) {
    const auto world = make_world();
    if (world == nullptr) {
      return 90;
    }
    const physics::Entity floor =
        add_box(*world, math::Vec3(10.0F, 0.5F, 10.0F),
                math::Vec3(0.0F, 0.0F, 0.0F), math::Quat(), 0.0F);
    const physics::Entity box =
        add_box(*world, math::Vec3(0.5F, 0.5F, 0.5F),
                math::Vec3(0.0F, 0.99F, 0.0F), math::Quat(), 1.0F);
    for (int i = 0; i < 5; ++i) {
      run_step(*world, /*integrate=*/true);
    }
    physics::PhysicsContext &ctx = world->physics_context();
    const physics::ContactManifold *m = manifold_between(ctx, floor, box);
    if (m == nullptr) {
      return 1;
    }
    const float whole = put_weight_on_a_diagonal(ctx, *m, 0.0F);
    runtime::Transform transform{};
    if (!(whole > 0.0F) || !world->get_transform(box, &transform)) {
      return 2;
    }
    transform.position.x += move.by;
    if (!world->add_transform(box, transform)) {
      return 3;
    }
    run_step(*world, /*integrate=*/true);

    m = manifold_between(ctx, floor, box);
    if ((m == nullptr) ||
        (m->contactCount != physics::ContactManifold::kMaxContacts)) {
      return 4;
    }
    // The planted split balances the box, so a solve that starts from it has
    // nothing left to correct but rounding; one from nothing splits the
    // weight over all four corners.
    const float off = weight_off_the_diagonal(*m, transform.position.x);
    if (move.matched ? (off > 0.01F * whole) : (off < 0.2F * whole)) {
      std::printf("FAIL contact_match: moved by %.2f, %.5f of %.5f is off the "
                  "diagonal\n",
                  static_cast<double>(move.by), static_cast<double>(off),
                  static_cast<double>(whole));
      return 5;
    }
  }
  return 0;
}

// Test: a frame none of the cache's pairs touched in leaves it empty.
int test_manifold_evict_all() noexcept {
  auto ctxPtr = make_ctx();
  if (ctxPtr == nullptr) {
    return 90;
  }
  physics::PhysicsContext &ctx = *ctxPtr;

  static_cast<void>(physics::manifold_acquire(ctx, make_entity(1U, 1U),
                                              make_entity(2U, 1U), 1U));
  static_cast<void>(physics::manifold_acquire(ctx, make_entity(3U, 1U),
                                              make_entity(4U, 1U), 1U));

  if (engine::tests::manifold_count(ctx) != 2U) {
    return 1;
  }

  physics::manifold_evict_stale(ctx, /*frameNumber=*/2U);
  if (engine::tests::manifold_count(ctx) != 0U) {
    return 2;
  }
  return 0;
}

// Test: a reused entity index with a new generation must not inherit the
// old pair's manifold or its accumulated impulse.
int test_manifold_generation_reuse_isolated() noexcept {
  auto ctxPtr = make_ctx();
  if (ctxPtr == nullptr) {
    return 90;
  }
  physics::PhysicsContext &ctx = *ctxPtr;

  const physics::Entity oldEntity = make_entity(7U, 1U);
  const physics::Entity partner = make_entity(2U, 1U);

  physics::ContactManifold *oldManifold =
      physics::manifold_acquire(ctx, oldEntity, partner, 1U);
  if (oldManifold == nullptr) {
    return 1;
  }
  oldManifold->contactCount = 1U;
  oldManifold->contacts[0U].accumulatedNormalImpulse = 5.0F;

  // Same index, new generation: must acquire a distinct fresh manifold.
  const physics::Entity reused = make_entity(7U, 2U);
  physics::ContactManifold *fresh =
      physics::manifold_acquire(ctx, reused, partner, 2U);
  if (fresh == nullptr) {
    return 2;
  }
  if (fresh == oldManifold) {
    std::printf("FAIL generation_reuse: stale manifold inherited\n");
    return 3;
  }
  if (fresh->contactCount != 0U) {
    return 4;
  }
  return 0;
}

// Test: two contexts never share manifolds (world-scoped storage).
int test_manifold_world_scoped() noexcept {
  auto ctxPtrA = make_ctx();
  auto ctxPtrB = make_ctx();
  if ((ctxPtrA == nullptr) || (ctxPtrB == nullptr)) {
    return 90;
  }
  physics::PhysicsContext &ctxA = *ctxPtrA;
  physics::PhysicsContext &ctxB = *ctxPtrB;

  static_cast<void>(physics::manifold_acquire(ctxA, make_entity(1U, 1U),
                                              make_entity(2U, 1U), 1U));

  if (engine::tests::manifold_count(ctxA) != 1U) {
    return 1;
  }
  if (engine::tests::manifold_count(ctxB) != 0U) {
    std::printf("FAIL world_scoped: context B sees %zu manifolds\n",
                engine::tests::manifold_count(ctxB));
    return 2;
  }
  return 0;
}

// Test: acquiring a stored pair in flipped order restarts the manifold
// (mirrored points/impulses must not replay from the wrong perspective).
int test_manifold_flipped_order_restarts() noexcept {
  auto ctxPtr = make_ctx();
  if (ctxPtr == nullptr) {
    return 90;
  }
  physics::PhysicsContext &ctx = *ctxPtr;

  const physics::Entity a = make_entity(1U, 1U);
  const physics::Entity b = make_entity(2U, 1U);

  physics::ContactManifold *first = physics::manifold_acquire(ctx, a, b, 1U);
  if (first == nullptr) {
    return 1;
  }
  first->contactCount = 2U;

  physics::ContactManifold *flipped = physics::manifold_acquire(ctx, b, a, 2U);
  if (flipped != first) {
    return 2;
  }
  if (flipped->contactCount != 0U) {
    return 3;
  }
  if (!(flipped->entityA == b) || !(flipped->entityB == a)) {
    return 4;
  }
  return 0;
}

} // namespace

/// Runs this executable or test program.
int main() {
  struct TestCase {
    const char *name;
    int (*func)();
  };

  const TestCase tests[] = {
      {"manifold_add_and_fill", test_manifold_add_and_fill},
      {"manifold_overflow_reduces", test_manifold_overflow_reduces},
      {"manifold_evict_stale", test_manifold_evict_stale},
      {"manifold_contact_match", test_manifold_contact_match},
      {"manifold_evict_all", test_manifold_evict_all},
      {"manifold_generation_reuse_isolated",
       test_manifold_generation_reuse_isolated},
      {"manifold_world_scoped", test_manifold_world_scoped},
      {"manifold_flipped_order_restarts", test_manifold_flipped_order_restarts},
  };

  int failures = 0;
  for (const auto &tc : tests) {
    const int result = tc.func();
    if (result != 0) {
      std::printf("FAIL %s (code %d)\n", tc.name, result);
      ++failures;
    } else {
      std::printf("PASS %s\n", tc.name);
    }
  }

  if (failures > 0) {
    std::printf("%d test(s) failed\n", failures);
    return 1;
  }
  std::printf("All manifold tests passed\n");
  return 0;
}

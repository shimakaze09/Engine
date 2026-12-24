// Declares physics bridge types and APIs for the Engine runtime world.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/physics/collider.h"
#include "engine/physics/physics.h"
#include "engine/physics/physics_query.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

// PhysicsRaycastHit is defined in engine::physics (physics_types.h),
// re-exported here for runtime callers.
using engine::physics::PhysicsRaycastHit;

/// Integrates one fixed step of the rigid bodies in one dense-index chunk;
/// parallel-safe with disjoint ranges. False, with nothing moved, outside
/// the Simulation phase and for a step that is not finite and positive.
bool step_physics_range(World &world, std::size_t startIndex, std::size_t count,
                        float deltaSeconds) noexcept;
/// Broadphase + narrow phase + constraint solve + sleep pass.
bool resolve_collisions(World &world,
                        float deltaSeconds = 1.0F / 60.0F) noexcept;

/// Sets the requested value for gravity.
void set_gravity(World &world, float x, float y, float z) noexcept;
/// Reads the world's gravity vector; false on null outputs.
bool get_gravity(const World &world, float *outX, float *outY,
                 float *outZ) noexcept;

/// Sets the requested value for collision dispatch.
void set_collision_dispatch(World &world,
                            physics::CollisionDispatchFn fn) noexcept;
/// Installs the run's trigger begin/end event callback.
void set_trigger_dispatch(World &world, physics::TriggerDispatchFn fn) noexcept;
/// Forwards the rendered frame's accumulated per-step collision pairs
/// (once per substep, in step order) to the registered dispatch, then the
/// frame's trigger begin and end events (in step order) to the trigger
/// dispatch.
void dispatch_collision_callbacks(World &world) noexcept;

// Every query below passes through trigger colliders.

/// Closest-hit raycast using a normalized copy of direction; false when
/// maxDistance is not finite and positive or nothing is hit within it.
/// skipEntity excludes that entity and the compound colliders it owns;
/// only colliders whose layer is in `mask` are hit.
bool raycast(const World &world, const math::Vec3 &origin,
             const math::Vec3 &direction, float maxDistance,
             PhysicsRaycastHit *outHit, Entity skipEntity = kInvalidEntity,
             std::uint32_t mask = 0xFFFFFFFFU) noexcept;

/// Creates a distance joint holding the entities `distance` apart;
/// kInvalidJointId on failure.
physics::JointId add_distance_joint(World &world, Entity entityA,
                                    Entity entityB, float distance) noexcept;
/// Creates a hinge joint about `axis` at `pivot`; kInvalidJointId on failure.
physics::JointId add_hinge_joint(World &world, Entity entityA, Entity entityB,
                                 const math::Vec3 &pivot,
                                 const math::Vec3 &axis) noexcept;
/// Creates a ball-socket joint at `pivot`; kInvalidJointId on failure.
physics::JointId add_ball_socket_joint(World &world, Entity entityA,
                                       Entity entityB,
                                       const math::Vec3 &pivot) noexcept;
/// Creates a slider joint along `axis`; kInvalidJointId on failure.
physics::JointId add_slider_joint(World &world, Entity entityA, Entity entityB,
                                  const math::Vec3 &axis) noexcept;
/// Creates a spring joint (rest length, stiffness, damping);
/// kInvalidJointId on failure.
physics::JointId add_spring_joint(World &world, Entity entityA, Entity entityB,
                                  float restLength, float stiffness,
                                  float damping) noexcept;
/// Creates a fixed joint locking both bodies; kInvalidJointId on failure.
physics::JointId add_fixed_joint(World &world, Entity entityA,
                                 Entity entityB) noexcept;
/// Sets ordered joint limits: twist radians within [-pi, pi] on hinges,
/// travel distance on sliders; false on a stale/invalid id,
/// wrong joint type, out-of-range limits, or outside the Input phase.
bool set_joint_limits(World &world, physics::JointId id, float minLimit,
                      float maxLimit) noexcept;
/// Releases the joint slot; false when the id no longer names
/// a live joint or the call is outside the Input phase. Safe with
/// kInvalidJointId (reports false, does not crash).
bool remove_joint(World &world, physics::JointId id) noexcept;

/// Clears the entity's sleep state so simulation resumes.
void wake_body(World &world, Entity entity) noexcept;
/// Returns whether is sleeping.
bool is_sleeping(const World &world, Entity entity) noexcept;

/// Sets the requested value for convex hull data.
bool set_convex_hull_data(World &world, Entity entity,
                          const physics::ConvexHullData &hull) noexcept;
/// Entity's convex-hull payload, or nullptr when none is set.
const physics::ConvexHullData *get_convex_hull_data(
    const World &world, Entity entity) noexcept;

/// Sets the requested value for heightfield data.
bool set_heightfield_data(World &world, Entity entity,
                          const physics::HeightfieldData &hf) noexcept;
/// Entity's heightfield payload, or nullptr when none is set.
const physics::HeightfieldData *get_heightfield_data(
    const World &world, Entity entity) noexcept;

/// Installs `mesh` as the triangles the TriMesh collider on `entity`
/// collides with (Input phase, like the collider itself).
bool set_tri_mesh_data(World &world, Entity entity,
                       const physics::TriMeshRef &mesh) noexcept;
/// The mesh the TriMesh collider on `entity` collides with, or nullptr.
const physics::TriMeshData *get_tri_mesh_data(const World &world,
                                              Entity entity) noexcept;
/// The world geometry of the collider on `entity` at `worldMatrix`, with
/// the hull or mesh its shape uses; false when it has none to build.
bool collider_world_geometry(
    const World &world, Entity entity, const Collider &collider,
    const math::Mat4 &worldMatrix,
    physics::ColliderWorldGeometry *outGeometry) noexcept;

// Physics queries (P1-M3-D)
/// Returns the nearest maxHits intersections sorted by distance, normalizing
/// direction internally; maxDistance must be finite and positive. skipEntity
/// follows the raycast rule.
std::size_t raycast_all(const World &world, const math::Vec3 &origin,
                        const math::Vec3 &direction, float maxDistance,
                        PhysicsRaycastHit *outHits, std::size_t maxHits,
                        std::uint32_t mask = 0xFFFFFFFFU,
                        Entity skipEntity = kInvalidEntity) noexcept;

/// Collects entity indices overlapping the sphere (mask-filtered);
/// returns the hit count.
std::size_t overlap_sphere(const World &world, const math::Vec3 &center,
                           float radius, std::uint32_t *outEntityIndices,
                           std::size_t maxResults,
                           std::uint32_t mask = 0xFFFFFFFFU) noexcept;

/// Collects entity indices overlapping the AABB (mask-filtered);
/// returns the hit count.
std::size_t overlap_box(const World &world, const math::Vec3 &center,
                        const math::Vec3 &halfExtents,
                        std::uint32_t *outEntityIndices, std::size_t maxResults,
                        std::uint32_t mask = 0xFFFFFFFFU) noexcept;

/// Sweeps a sphere along a normalized copy of direction; maxDistance must be
/// finite and positive. skipEntity excludes that entity's colliders and any
/// compound-body colliders it owns.
bool sweep_sphere(const World &world, const math::Vec3 &origin, float radius,
                  const math::Vec3 &direction, float maxDistance,
                  physics::SweepHit *outHit, std::uint32_t mask = 0xFFFFFFFFU,
                  Entity skipEntity = kInvalidEntity) noexcept;

/// Sweeps an AABB along a normalized copy of direction; maxDistance must be
/// finite and positive. skipEntity excludes that entity's colliders and any
/// compound-body colliders it owns.
bool sweep_box(const World &world, const math::Vec3 &center,
               const math::Vec3 &halfExtents, const math::Vec3 &direction,
               float maxDistance, physics::SweepHit *outHit,
               std::uint32_t mask = 0xFFFFFFFFU,
               Entity skipEntity = kInvalidEntity) noexcept;

/// Sweeps a capsule between hemisphere centers pointA and pointB along a
/// normalized copy of direction (physics::sweep_capsule); maxDistance must
/// be finite and positive, and skipEntity follows the other sweeps' rule.
bool sweep_capsule(const World &world, const math::Vec3 &pointA,
                   const math::Vec3 &pointB, float radius,
                   const math::Vec3 &direction, float maxDistance,
                   physics::SweepHit *outHit, std::uint32_t mask = 0xFFFFFFFFU,
                   Entity skipEntity = kInvalidEntity) noexcept;

} // namespace engine::runtime

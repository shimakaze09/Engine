// The shape payloads a collider's shape may need beyond its own fields (a
// convex hull, a heightfield, a triangle mesh), the world geometry built
// from them, and the physics cvars with their per-step cache.

#pragma once

#include "engine/physics/collider.h"
#include "engine/physics/physics_types.h"
#include "engine/physics/tri_mesh.h"

namespace engine::physics {

struct PhysicsContext;

/// Registers physics runtime CVars. Call after core::initialize_cvars().
bool register_physics_cvars() noexcept;

/// Copies the physics cvars consumed during stepping into the context's
/// per-step cache. Must run once per fixed step on the serial begin-step
/// path (before any physics chunk job) so the parallel section never
/// touches the global cvar mutex.
void refresh_step_cvar_cache(PhysicsContext &context) noexcept;

/// Installs `hull` as the convex hull the collider on `entity` collides
/// with, replacing any it had. False, with nothing changed, for a hull that
/// fails validation or when every hull slot is taken (kMaxConvexHulls).
bool set_convex_hull_data(PhysicsContext &context, Entity entity,
                          const ConvexHullData &hull) noexcept;
/// The convex hull installed for `entity`, or nullptr.
const ConvexHullData *get_convex_hull_data(const PhysicsContext &context,
                                           Entity entity) noexcept;
/// Removes non-primitive shape payload data for an entity.
void remove_shape_payloads(PhysicsContext &context, Entity entity) noexcept;
/// Drops the payloads that the given collider shape cannot consume, so a
/// collider replaced with a different shape never keeps a stale hull,
/// heightfield or mesh resident. Analytic shapes keep no payload at all.
void prune_incompatible_shape_payloads(PhysicsContext &context, Entity entity,
                                       ColliderShape shape) noexcept;
/// Installs `heightfield` as the terrain the collider on `entity` collides
/// with, replacing any it had. False, with nothing changed, for data that
/// fails validation or when every heightfield slot is taken
/// (kMaxHeightfields).
bool set_heightfield_data(PhysicsContext &context, Entity entity,
                          const HeightfieldData &heightfield) noexcept;
/// The heightfield installed for `entity`, or nullptr.
const HeightfieldData *get_heightfield_data(const PhysicsContext &context,
                                            Entity entity) noexcept;
/// Installs `mesh` as the triangles the TriMesh collider on `entity`
/// collides with, sharing it with every other collider that uses it.
/// False, with nothing changed, for an empty reference or when
/// kMaxTriMeshColliders colliders already have one.
bool set_tri_mesh_data(PhysicsContext &context, Entity entity,
                       const TriMeshRef &mesh) noexcept;
/// Builds the world geometry of the collider on `entity` with the payload
/// its shape uses (a hull, a mesh, a heightfield's samples), as
/// make_collider_world_geometry does.
bool make_installed_collider_geometry(
    const PhysicsContext &context, Entity entity, const Collider &collider,
    const math::Mat4 &worldMatrix, ColliderWorldGeometry *outGeometry) noexcept;
/// The mesh the TriMesh collider on `entity` collides with, or nullptr.
const TriMeshData *get_tri_mesh_data(const PhysicsContext &context,
                                     Entity entity) noexcept;

} // namespace engine::physics

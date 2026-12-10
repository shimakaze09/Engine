// Declares a TriMesh or Heightfield triangle carried into world space as a
// convex shape GJK can use: the narrow phase, CCD, the scene queries and
// the character move all meet a mesh or a terrain one triangle at a time
// through it, never by its bounds.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/math/aabb.h"
#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/physics/collider.h"
#include "engine/physics/tri_mesh.h"

namespace engine::physics {

/// One mesh or heightfield triangle in world space.
struct WorldTriangle final {
  math::Vec3 v[3]{};
  math::Vec3 center{};
  /// Unit face normal; its side is the caller's to choose.
  math::Vec3 normal{};
};

/// Triangle `triangle` of the mesh or heightfield `meshGeometry` collides
/// with, in world space; false for one it does not have or that has no
/// area once transformed.
bool world_triangle(const ColliderWorldGeometry &meshGeometry,
                    std::uint32_t triangle, WorldTriangle *out) noexcept;

/// GJK support of a WorldTriangle (`data`).
math::Vec3 support_world_triangle(const void *data, const math::Vec3 &center,
                                  const math::Vec3 &direction) noexcept;

/// The box in the mesh's or heightfield's local space around the world box
/// `box`, for finding the triangles near something in world space.
math::AABB world_box_into_mesh(const ColliderWorldGeometry &meshGeometry,
                               const math::AABB &box) noexcept;

/// Triangles one pair or one sweep considers. A collider over more than
/// this many keeps the lowest-numbered ones.
inline constexpr std::size_t kMaxTriMeshCandidates = 256U;

/// Whether `geometry` is a whole TriMesh or Heightfield with its triangles
/// installed, rather than one of its triangles or a convex shape: it has
/// no volume of its own and is met one triangle at a time.
bool whole_triangle_shape(const ColliderWorldGeometry &geometry) noexcept;

/// Writes the numbers of the triangles of the whole triangle shape `shape`
/// that may meet the world box `worldBox` into `out`, lowest first, up to
/// `capacity`; returns how many there are, which may be more. For a
/// heightfield these are the triangles of the cells the box covers in x
/// and z. 0 for a shape whole_triangle_shape refuses.
std::size_t collect_shape_triangles(const ColliderWorldGeometry &shape,
                                    const math::AABB &worldBox,
                                    std::uint32_t *out,
                                    std::size_t capacity) noexcept;

/// `shapeGeometry` (a TriMesh or Heightfield) narrowed to its triangle
/// `triangle`: a convex piece with that triangle's support, world bounds
/// and centroid. False for a triangle with no area or one it does not
/// have.
bool triangle_piece(const ColliderWorldGeometry &shapeGeometry,
                    std::uint32_t triangle,
                    ColliderWorldGeometry *outPiece) noexcept;

/// Calls `visit(piece)` for each convex piece of `shape` that may meet the
/// world box `worldBox`: the shape itself, or for a whole TriMesh or
/// Heightfield each of its triangles there, lowest first (at most
/// kMaxTriMeshCandidates). Stops when `visit` returns false. Every query
/// that tests a collider with GJK goes through this, so a mesh or a
/// terrain is met by its triangles and never by its bounds.
template <typename Visit>
void for_each_shape_piece(const ColliderWorldGeometry &shape,
                          const math::AABB &worldBox, Visit visit) noexcept {
  if (!whole_triangle_shape(shape)) {
    static_cast<void>(visit(shape));
    return;
  }
  std::uint32_t triangles[kMaxTriMeshCandidates] = {};
  const std::size_t found = collect_shape_triangles(
      shape, worldBox, triangles, kMaxTriMeshCandidates);
  const std::size_t count =
      (found < kMaxTriMeshCandidates) ? found : kMaxTriMeshCandidates;
  ColliderWorldGeometry piece{};
  for (std::size_t i = 0U; i < count; ++i) {
    if (triangle_piece(shape, triangles[i], &piece) && !visit(piece)) {
      return;
    }
  }
}

} // namespace engine::physics

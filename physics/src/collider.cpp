// Builds affine world geometry and support mappings for physics colliders.

#include "engine/physics/collider.h"

#include "engine/math/transform.h"
#include "engine/math/vec4.h"

#include <cmath>
#include <cstddef>
#include <utility>

namespace engine::physics {
namespace {

[[nodiscard]] bool finite(float value) noexcept { return std::isfinite(value); }

[[nodiscard]] bool finite(const math::Vec3 &value) noexcept {
  return finite(value.x) && finite(value.y) && finite(value.z);
}

[[nodiscard]] bool finite(const math::Quat &value) noexcept {
  return finite(value.x) && finite(value.y) && finite(value.z) &&
         finite(value.w);
}

[[nodiscard]] bool finite(const math::Mat4 &value) noexcept {
  for (const math::Vec4 &column : value.columns) {
    if (!finite(column.x) || !finite(column.y) || !finite(column.z) ||
        !finite(column.w)) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] bool affine(const math::Mat4 &value) noexcept {
  constexpr float epsilon = 1.0e-6F;
  return std::fabs(value.columns[0].w) <= epsilon &&
         std::fabs(value.columns[1].w) <= epsilon &&
         std::fabs(value.columns[2].w) <= epsilon &&
         std::fabs(value.columns[3].w - 1.0F) <= epsilon;
}

[[nodiscard]] math::Vec3
support_direction_local(const math::Mat4 &localToWorld,
                        const math::Vec3 &worldDirection) noexcept {
  return math::Vec3(worldDirection.x * localToWorld.columns[0].x +
                        worldDirection.y * localToWorld.columns[0].y +
                        worldDirection.z * localToWorld.columns[0].z,
                    worldDirection.x * localToWorld.columns[1].x +
                        worldDirection.y * localToWorld.columns[1].y +
                        worldDirection.z * localToWorld.columns[1].z,
                    worldDirection.x * localToWorld.columns[2].x +
                        worldDirection.y * localToWorld.columns[2].y +
                        worldDirection.z * localToWorld.columns[2].z);
}

[[nodiscard]] math::Vec3 signed_extent(const math::Vec3 &direction,
                                       const math::Vec3 &extent) noexcept {
  return math::Vec3(direction.x >= 0.0F ? extent.x : -extent.x,
                    direction.y >= 0.0F ? extent.y : -extent.y,
                    direction.z >= 0.0F ? extent.z : -extent.z);
}

/// The farthest of `count` points along `direction`, the first on a tie.
template <typename Point>
[[nodiscard]] math::Vec3 farthest_point(std::size_t count, Point point,
                                        const math::Vec3 &direction) noexcept {
  std::size_t best = 0U;
  float bestProjection = math::dot(point(0U), direction);
  for (std::size_t index = 1U; index < count; ++index) {
    const float projection = math::dot(point(index), direction);
    if (projection > bestProjection) {
      bestProjection = projection;
      best = index;
    }
  }
  return point(best);
}

[[nodiscard]] math::Vec3 sphere_support(float radius,
                                        const math::Vec3 &direction) noexcept {
  const float lengthSquared = math::dot(direction, direction);
  if (!(lengthSquared > 0.0F) || !finite(lengthSquared)) {
    return math::Vec3(0.0F, 0.0F, 0.0F);
  }
  return math::mul(direction, radius / std::sqrt(lengthSquared));
}

[[nodiscard]] math::Vec3 capsule_support(const math::Vec3 &halfExtents,
                                         const math::Vec3 &direction) noexcept {
  math::Vec3 point(
      0.0F, direction.y >= 0.0F ? halfExtents.y : -halfExtents.y, 0.0F);
  // Only a usable direction moves off the tip: adding a zero offset would
  // turn a -0.0 tip into +0.0 and change the bits the step hashes.
  const float lengthSquared = math::dot(direction, direction);
  if ((lengthSquared > 0.0F) && finite(lengthSquared)) {
    point = math::add(point, math::mul(direction, halfExtents.x /
                                                      std::sqrt(lengthSquared)));
  }
  return point;
}

/// A whole TriMesh's support is the box around it; one triangle's is the
/// farthest of its corners.
[[nodiscard]] math::Vec3 tri_mesh_support(const ColliderWorldGeometry &geometry,
                                          const math::Vec3 &direction) noexcept {
  const TriMeshData *const mesh = geometry.triMesh;
  if ((mesh == nullptr) || (geometry.triangle >= mesh->triangle_count())) {
    return math::add(geometry.localCenter,
                     signed_extent(direction, geometry.halfExtents));
  }
  return farthest_point(
      3U,
      [&](std::size_t k) noexcept { return mesh->corner(geometry.triangle, k); },
      direction);
}

/// A whole heightfield's support is its authored box; one cell
/// triangle's is the farthest of its corners.
[[nodiscard]] math::Vec3
heightfield_support(const ColliderWorldGeometry &geometry,
                    const math::Vec3 &direction) noexcept {
  const HeightfieldData *const field = geometry.heightfield;
  if ((field == nullptr) || (geometry.triangle >= field->triangle_count())) {
    return signed_extent(direction, geometry.halfExtents);
  }
  return farthest_point(
      3U,
      [&](std::size_t k) noexcept {
        return field->corner(geometry.triangle, k);
      },
      direction);
}

[[nodiscard]] math::Vec3 hull_support(const ConvexHullData *hull,
                                      const math::Vec3 &direction) noexcept {
  if ((hull == nullptr) || (hull->vertexCount == 0U)) {
    return math::Vec3(0.0F, 0.0F, 0.0F);
  }
  return farthest_point(
      hull->vertexCount,
      [&](std::size_t index) noexcept { return hull->vertices[index]; },
      direction);
}

[[nodiscard]] math::Vec3
local_support_point(const ColliderWorldGeometry &geometry,
                    const math::Vec3 &localDirection) noexcept {
  switch (geometry.shape) {
  case math::ColliderShape::AABB:
    return signed_extent(localDirection, geometry.halfExtents);
  case math::ColliderShape::Heightfield:
    return heightfield_support(geometry, localDirection);
  case math::ColliderShape::TriMesh:
    return tri_mesh_support(geometry, localDirection);
  case math::ColliderShape::Sphere:
    return sphere_support(geometry.halfExtents.x, localDirection);
  case math::ColliderShape::Capsule:
    return capsule_support(geometry.halfExtents, localDirection);
  case math::ColliderShape::ConvexHull:
    return hull_support(geometry.convexHull, localDirection);
  }
  // Geometry shape is validated at construction (valid_shape in
  // make_collider_world_geometry), so the switch is exhaustive.
  std::unreachable();
}

[[nodiscard]] bool valid_shape(const math::ColliderShape shape) noexcept {
  switch (shape) {
  case math::ColliderShape::AABB:
  case math::ColliderShape::Sphere:
  case math::ColliderShape::Capsule:
  case math::ColliderShape::ConvexHull:
  case math::ColliderShape::Heightfield:
  case math::ColliderShape::TriMesh:
    return true;
  }
  return false;
}

} // namespace

std::size_t HeightfieldData::triangle_count() const noexcept {
  if ((rows < 2U) || (columns < 2U)) {
    return 0U;
  }
  return (rows - 1U) * (columns - 1U) * 2U;
}

math::Vec3 HeightfieldData::vertex(std::size_t column,
                                   std::size_t row) const noexcept {
  const float width = static_cast<float>(columns - 1U) * spacingX;
  const float depth = static_cast<float>(rows - 1U) * spacingZ;
  return math::Vec3((-width * 0.5F) + (static_cast<float>(column) * spacingX),
                    heights[(row * columns) + column],
                    (-depth * 0.5F) + (static_cast<float>(row) * spacingZ));
}

math::Vec3 HeightfieldData::corner(std::uint32_t triangle,
                                   std::size_t k) const noexcept {
  const std::size_t cell = triangle / 2U;
  const std::size_t column = cell % (columns - 1U);
  const std::size_t row = cell / (columns - 1U);
  // Both halves share the diagonal (column + 1, row)-(column, row + 1):
  // the first adds (column, row), the second (column + 1, row + 1).
  if ((triangle % 2U) == 0U) {
    return (k == 0U)   ? vertex(column, row)
           : (k == 1U) ? vertex(column, row + 1U)
                       : vertex(column + 1U, row);
  }
  return (k == 0U)   ? vertex(column + 1U, row)
         : (k == 1U) ? vertex(column, row + 1U)
                     : vertex(column + 1U, row + 1U);
}

bool make_collider_world_geometry(const math::Collider &collider,
                                  const math::Mat4 &entityWorldMatrix,
                                  const ConvexHullData *const convexHull,
                                  ColliderWorldGeometry *const outGeometry,
                                  const TriMeshData *const triMesh) noexcept {
  if (outGeometry == nullptr || !finite(entityWorldMatrix) ||
      !affine(entityWorldMatrix) || !finite(collider.localPosition) ||
      !finite(collider.localRotation) || !finite(collider.halfExtents) ||
      !valid_shape(collider.shape)) {
    return false;
  }
  constexpr float minimumRotationLengthSquared = 1.0e-12F;
  const float rotationLengthSquared =
      math::dot(collider.localRotation, collider.localRotation);
  if (!finite(rotationLengthSquared) ||
      rotationLengthSquared <= minimumRotationLengthSquared) {
    return false;
  }

  // A ConvexHull collider with no payload — the hull slots were exhausted
  // when it was installed, which World::add_collider logs — collides and
  // answers queries as the axis-aligned box of its half extents. Refusing
  // it removed the entity from every pair and every query while the log
  // promised a box fallback. A payload that is present but
  // malformed is still refused.
  math::ColliderShape shape = collider.shape;
  if (collider.shape == math::ColliderShape::ConvexHull) {
    if (convexHull == nullptr) {
      shape = math::ColliderShape::AABB;
    } else {
      if (convexHull->vertexCount == 0U ||
          convexHull->vertexCount > ConvexHullData::kMaxVertices) {
        return false;
      }
      for (std::size_t index = 0U; index < convexHull->vertexCount;
           ++index) {
        if (!finite(convexHull->vertices[index])) {
          return false;
        }
      }
    }
  }

  if ((collider.shape == math::ColliderShape::TriMesh) &&
      ((triMesh == nullptr) || (triMesh->triangle_count() == 0U))) {
    return false;
  }

  ColliderWorldGeometry geometry{};
  geometry.localToWorld =
      math::mul(entityWorldMatrix,
                math::compose_trs(collider.localPosition,
                                  math::normalize(collider.localRotation),
                                  math::Vec3(1.0F, 1.0F, 1.0F)));
  if (!finite(geometry.localToWorld) || !affine(geometry.localToWorld) ||
      !math::inverse(geometry.localToWorld, &geometry.worldToLocal) ||
      !finite(geometry.worldToLocal)) {
    return false;
  }

  geometry.center = math::transform_point(geometry.localToWorld,
                                          math::Vec3(0.0F, 0.0F, 0.0F));
  geometry.shape = shape;
  geometry.halfExtents = math::Vec3(std::fabs(collider.halfExtents.x),
                                    std::fabs(collider.halfExtents.y),
                                    std::fabs(collider.halfExtents.z));
  geometry.convexHull =
      (shape == math::ColliderShape::ConvexHull) ? convexHull : nullptr;
  if (shape == math::ColliderShape::TriMesh) {
    // The mesh's own bounds, never the authored half extents: a mesh is
    // where its triangles are.
    const math::AABB &bounds = triMesh->local_bounds();
    geometry.triMesh = triMesh;
    geometry.localCenter = math::mul(math::add(bounds.min, bounds.max), 0.5F);
    geometry.halfExtents = math::mul(math::sub(bounds.max, bounds.min), 0.5F);
  }

  const math::Vec3 positiveX =
      collider_support_point(geometry, math::Vec3(1.0F, 0.0F, 0.0F));
  const math::Vec3 negativeX =
      collider_support_point(geometry, math::Vec3(-1.0F, 0.0F, 0.0F));
  const math::Vec3 positiveY =
      collider_support_point(geometry, math::Vec3(0.0F, 1.0F, 0.0F));
  const math::Vec3 negativeY =
      collider_support_point(geometry, math::Vec3(0.0F, -1.0F, 0.0F));
  const math::Vec3 positiveZ =
      collider_support_point(geometry, math::Vec3(0.0F, 0.0F, 1.0F));
  const math::Vec3 negativeZ =
      collider_support_point(geometry, math::Vec3(0.0F, 0.0F, -1.0F));
  geometry.worldAabb = {math::Vec3(negativeX.x, negativeY.y, negativeZ.z),
                        math::Vec3(positiveX.x, positiveY.y, positiveZ.z)};

  if (!finite(geometry.center) || !finite(geometry.worldAabb.min) ||
      !finite(geometry.worldAabb.max)) {
    return false;
  }
  *outGeometry = geometry;
  return true;
}

math::Vec3 collider_support_point(const ColliderWorldGeometry &geometry,
                                  const math::Vec3 &worldDirection) noexcept {
  if (!finite(worldDirection) ||
      !(math::dot(worldDirection, worldDirection) > 0.0F)) {
    return geometry.center;
  }
  const math::Vec3 localDirection =
      support_direction_local(geometry.localToWorld, worldDirection);
  return math::transform_point(geometry.localToWorld,
                               local_support_point(geometry, localDirection));
}

} // namespace engine::physics

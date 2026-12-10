// Implements carrying TriMesh and Heightfield triangles and boxes between a
// shape's local space and the world, for the narrow phase, CCD, the scene
// queries and the character move.

#include "tri_mesh_world.h"

#include <algorithm>
#include <cmath>

#include "engine/math/vec4.h"

namespace engine::physics {

namespace {

/// Corner `k` of triangle `triangle` in the shape's local space; false when
/// the shape has no such triangle.
bool local_corner(const ColliderWorldGeometry &geometry,
                  std::uint32_t triangle, std::size_t k,
                  math::Vec3 *out) noexcept {
  if ((geometry.shape == math::ColliderShape::TriMesh) &&
      (geometry.triMesh != nullptr) &&
      (triangle < geometry.triMesh->triangle_count())) {
    *out = geometry.triMesh->corner(triangle, k);
    return true;
  }
  if ((geometry.shape == math::ColliderShape::Heightfield) &&
      (geometry.heightfield != nullptr) &&
      (triangle < geometry.heightfield->triangle_count())) {
    *out = geometry.heightfield->corner(triangle, k);
    return true;
  }
  return false;
}

/// Writes both triangles of the cell whose first triangle is `first`,
/// counting them whether or not they fit `capacity`.
void collect_cell(std::uint32_t first, std::uint32_t *out,
                  std::size_t capacity, std::size_t *found) noexcept {
  for (std::uint32_t half = 0U; half < 2U; ++half) {
    if (*found < capacity) {
      out[*found] = first + half;
    }
    ++*found;
  }
}

/// The heightfield cells under `local` (the heightfield's local space),
/// two triangles each, row by row; see collect_shape_triangles.
std::size_t collect_heightfield_triangles(const HeightfieldData &field,
                                          const math::AABB &local,
                                          std::uint32_t *out,
                                          std::size_t capacity) noexcept {
  if (field.triangle_count() == 0U) {
    return 0U;
  }
  const float lastColumn = static_cast<float>(field.columns - 1U);
  const float lastRow = static_cast<float>(field.rows - 1U);
  const float x0 = (local.min.x + (lastColumn * field.spacingX * 0.5F)) /
                   field.spacingX;
  const float x1 = (local.max.x + (lastColumn * field.spacingX * 0.5F)) /
                   field.spacingX;
  const float z0 =
      (local.min.z + (lastRow * field.spacingZ * 0.5F)) / field.spacingZ;
  const float z1 =
      (local.max.z + (lastRow * field.spacingZ * 0.5F)) / field.spacingZ;
  // Written so a NaN bound refuses rather than passes.
  if (!((x1 >= 0.0F) && (x0 <= lastColumn) && (z1 >= 0.0F) &&
        (z0 <= lastRow))) {
    return 0U;
  }
  const auto cell = [](float at, float last) noexcept {
    return static_cast<std::size_t>(
        std::clamp(std::floor(at), 0.0F, last - 1.0F));
  };
  const std::size_t columnFirst = cell(x0, lastColumn);
  const std::size_t columnLast = cell(x1, lastColumn);
  const std::size_t rowFirst = cell(z0, lastRow);
  const std::size_t rowLast = cell(z1, lastRow);
  std::size_t found = 0U;
  for (std::size_t row = rowFirst; row <= rowLast; ++row) {
    for (std::size_t column = columnFirst; column <= columnLast; ++column) {
      collect_cell(static_cast<std::uint32_t>(
                       2U * ((row * (field.columns - 1U)) + column)),
                   out, capacity, &found);
    }
  }
  return found;
}

} // namespace

bool whole_triangle_shape(const ColliderWorldGeometry &geometry) noexcept {
  if (geometry.triangle != kWholeShape) {
    return false;
  }
  return ((geometry.shape == math::ColliderShape::TriMesh) &&
          (geometry.triMesh != nullptr)) ||
         ((geometry.shape == math::ColliderShape::Heightfield) &&
          (geometry.heightfield != nullptr));
}

std::size_t collect_shape_triangles(const ColliderWorldGeometry &shape,
                                    const math::AABB &worldBox,
                                    std::uint32_t *out,
                                    std::size_t capacity) noexcept {
  if (!whole_triangle_shape(shape) || (out == nullptr)) {
    return 0U;
  }
  const math::AABB local = world_box_into_mesh(shape, worldBox);
  if (shape.shape == math::ColliderShape::Heightfield) {
    return collect_heightfield_triangles(*shape.heightfield, local, out,
                                         capacity);
  }
  return collect_tri_mesh_triangles(*shape.triMesh, local, out, capacity);
}

bool world_triangle(const ColliderWorldGeometry &meshGeometry,
                    std::uint32_t triangle, WorldTriangle *out) noexcept {
  if (out == nullptr) {
    return false;
  }
  for (std::size_t k = 0U; k < 3U; ++k) {
    math::Vec3 corner{};
    if (!local_corner(meshGeometry, triangle, k, &corner)) {
      return false;
    }
    out->v[k] = math::transform_point(meshGeometry.localToWorld, corner);
  }
  out->center = math::mul(math::add(math::add(out->v[0], out->v[1]), out->v[2]),
                          1.0F / 3.0F);
  const math::Vec3 normal = math::cross(math::sub(out->v[1], out->v[0]),
                                        math::sub(out->v[2], out->v[0]));
  const float length = math::length(normal);
  if (!(length > 0.0F) || !std::isfinite(length)) {
    return false;
  }
  out->normal = math::mul(normal, 1.0F / length);
  return true;
}

math::Vec3 support_world_triangle(const void *data,
                                  const math::Vec3 & /*center*/,
                                  const math::Vec3 &direction) noexcept {
  const auto *triangle = static_cast<const WorldTriangle *>(data);
  std::size_t best = 0U;
  float bestProjection = math::dot(triangle->v[0], direction);
  for (std::size_t i = 1U; i < 3U; ++i) {
    const float projection = math::dot(triangle->v[i], direction);
    if (projection > bestProjection) {
      bestProjection = projection;
      best = i;
    }
  }
  return triangle->v[best];
}

bool triangle_piece(const ColliderWorldGeometry &meshGeometry,
                    std::uint32_t triangle,
                    ColliderWorldGeometry *outPiece) noexcept {
  WorldTriangle corners{};
  if ((outPiece == nullptr) ||
      !world_triangle(meshGeometry, triangle, &corners)) {
    return false;
  }
  *outPiece = meshGeometry;
  outPiece->triangle = triangle;
  outPiece->center = corners.center;
  outPiece->worldAabb = math::AABB{corners.v[0], corners.v[0]};
  for (std::size_t k = 1U; k < 3U; ++k) {
    math::AABB &box = outPiece->worldAabb;
    box.min = math::Vec3(std::min(box.min.x, corners.v[k].x),
                         std::min(box.min.y, corners.v[k].y),
                         std::min(box.min.z, corners.v[k].z));
    box.max = math::Vec3(std::max(box.max.x, corners.v[k].x),
                         std::max(box.max.y, corners.v[k].y),
                         std::max(box.max.z, corners.v[k].z));
  }
  return true;
}

math::AABB world_box_into_mesh(const ColliderWorldGeometry &meshGeometry,
                               const math::AABB &box) noexcept {
  math::AABB local{};
  for (int corner = 0; corner < 8; ++corner) {
    const math::Vec3 world((corner & 1) ? box.max.x : box.min.x,
                           (corner & 2) ? box.max.y : box.min.y,
                           (corner & 4) ? box.max.z : box.min.z);
    const math::Vec3 p =
        math::transform_point(meshGeometry.worldToLocal, world);
    if (corner == 0) {
      local = math::AABB{p, p};
      continue;
    }
    local.min =
        math::Vec3(std::min(local.min.x, p.x), std::min(local.min.y, p.y),
                   std::min(local.min.z, p.z));
    local.max =
        math::Vec3(std::max(local.max.x, p.x), std::max(local.max.y, p.y),
                   std::max(local.max.z, p.z));
  }
  return local;
}

} // namespace engine::physics

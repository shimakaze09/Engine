// Implements the Scene view's collider gizmo declared in
// editor_collider_gizmo.h: one wireframe builder per collider shape, all
// emitting into the depth-tested debug line pass.

#include "editor_collider_gizmo.h"

#include <cmath>
#include <cstddef>

#include "engine/core/debug_draw.h"
#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/physics/collider.h"
#include "engine/runtime/interpolated_transform.h"
#include "engine/runtime/physics_bridge.h"

namespace engine::editor {

namespace {

constexpr core::DebugColor kColliderWireColor{0.16F, 1.0F, 0.47F, 0.86F};
constexpr float kPi = 3.14159265359F;

/// A circle in one collider-frame plane: `axisU` and `axisV` index the
/// two axes (0 = x, 1 = y, 2 = z) it spans.
struct PlaneCircle final {
  math::Vec3 center{};
  float radius = 0.0F;
  int axisU = 0;
  int axisV = 1;
};

/// Emits one collider-frame segment as a depth-tested world debug line.
void emit_segment(const math::Mat4 &localToWorld, const math::Vec3 &from,
                  const math::Vec3 &to) noexcept {
  const math::Vec3 worldFrom = math::transform_point(localToWorld, from);
  const math::Vec3 worldTo = math::transform_point(localToWorld, to);
  core::debug_draw_line({worldFrom.x, worldFrom.y, worldFrom.z},
                        {worldTo.x, worldTo.y, worldTo.z}, kColliderWireColor);
}

/// Emits the 12 edges of a collider-frame box around center.
void emit_box(const math::Mat4 &localToWorld, const math::Vec3 &center,
              const math::Vec3 &halfExtents) noexcept {
  math::Vec3 corners[8]{};
  for (std::size_t corner = 0U; corner < 8U; ++corner) {
    corners[corner] = math::Vec3(
        center.x + (((corner & 1U) != 0U) ? halfExtents.x : -halfExtents.x),
        center.y + (((corner & 2U) != 0U) ? halfExtents.y : -halfExtents.y),
        center.z + (((corner & 4U) != 0U) ? halfExtents.z : -halfExtents.z));
  }

  // Corner indices are bit-encoded (x=1, y=2, z=4); every edge joins two
  // corners that differ in exactly one bit.
  static constexpr int kEdges[24] = {
      0, 1, 2, 3, 4, 5, 6, 7, // x-aligned edges
      0, 2, 1, 3, 4, 6, 5, 7, // y-aligned edges
      0, 4, 1, 5, 2, 6, 3, 7  // z-aligned edges
  };
  for (int i = 0; i < 24; i += 2) {
    emit_segment(localToWorld, corners[kEdges[i]], corners[kEdges[i + 1]]);
  }
}

/// Emits `sweep` radians of `circle` from `startAngle`.
void emit_arc(const math::Mat4 &localToWorld, const PlaneCircle &circle,
              float startAngle, float sweep) noexcept {
  constexpr int kSegments = 16;
  math::Vec3 previous{};
  for (int i = 0; i <= kSegments; ++i) {
    const float angle =
        startAngle + (sweep * static_cast<float>(i)) / kSegments;
    float coords[3] = {circle.center.x, circle.center.y, circle.center.z};
    coords[circle.axisU] += circle.radius * std::cos(angle);
    coords[circle.axisV] += circle.radius * std::sin(angle);
    const math::Vec3 point(coords[0], coords[1], coords[2]);
    if (i > 0) {
      emit_segment(localToWorld, previous, point);
    }
    previous = point;
  }
}

void emit_circle(const math::Mat4 &localToWorld,
                 const PlaneCircle &circle) noexcept {
  emit_arc(localToWorld, circle, 0.0F, 2.0F * kPi);
}

/// Whether the hull edge from `from` to `to` is a crease: both ends lie on
/// two hull faces with distinct normals. A coplanar triangulation diagonal
/// lies on one face only and stays invisible.
bool is_hull_crease(const physics::ConvexHullData &hull,
                    const math::Vec3 &from, const math::Vec3 &to) noexcept {
  constexpr float kOnPlaneEpsilon = 1.0e-3F;
  constexpr float kCoplanarNormalDot = 0.9999F;
  const physics::ConvexHullData::Plane *firstFace = nullptr;
  for (std::size_t p = 0U; p < hull.planeCount; ++p) {
    const physics::ConvexHullData::Plane &plane = hull.planes[p];
    if ((std::fabs(math::dot(plane.normal, from) - plane.distance) >
         kOnPlaneEpsilon) ||
        (std::fabs(math::dot(plane.normal, to) - plane.distance) >
         kOnPlaneEpsilon)) {
      continue;
    }
    if (firstFace == nullptr) {
      firstFace = &plane;
    } else if (math::dot(firstFace->normal, plane.normal) <
               kCoplanarNormalDot) {
      return true;
    }
  }
  return false;
}

/// Emits a convex hull's crease edges.
void emit_hull(const math::Mat4 &localToWorld,
               const physics::ConvexHullData &hull) noexcept {
  for (std::size_t u = 0U; u + 1U < hull.vertexCount; ++u) {
    for (std::size_t v = u + 1U; v < hull.vertexCount; ++v) {
      if (is_hull_crease(hull, hull.vertices[u], hull.vertices[v])) {
        emit_segment(localToWorld, hull.vertices[u], hull.vertices[v]);
      }
    }
  }
}

/// Emits a Y-axis capsule: its two rim circles, four side lines, and the
/// two half-circle profiles over each cap.
void emit_capsule(const math::Mat4 &localToWorld, float radius,
                  float halfHeight) noexcept {
  const math::Vec3 top(0.0F, halfHeight, 0.0F);
  const math::Vec3 bottom(0.0F, -halfHeight, 0.0F);
  emit_circle(localToWorld, {top, radius, 0, 2});
  emit_circle(localToWorld, {bottom, radius, 0, 2});
  constexpr float kSides[4][2] = {{1.0F, 0.0F}, {-1.0F, 0.0F},
                                  {0.0F, 1.0F}, {0.0F, -1.0F}};
  for (const auto &side : kSides) {
    const float x = side[0] * radius;
    const float z = side[1] * radius;
    emit_segment(localToWorld, math::Vec3(x, -halfHeight, z),
                 math::Vec3(x, halfHeight, z));
  }
  emit_arc(localToWorld, {top, radius, 0, 1}, 0.0F, kPi);
  emit_arc(localToWorld, {top, radius, 2, 1}, 0.0F, kPi);
  emit_arc(localToWorld, {bottom, radius, 0, 1}, kPi, kPi);
  emit_arc(localToWorld, {bottom, radius, 2, 1}, kPi, kPi);
}

/// Emits a hull's crease edges once it is a real solid, else the box
/// around it (or around the authored extents when there is no hull).
void emit_convex(const physics::ColliderWorldGeometry &geometry,
                 const runtime::Collider &collider) noexcept {
  const physics::ConvexHullData *hull = geometry.convexHull;
  if ((hull != nullptr) && (hull->vertexCount >= 4U) &&
      (hull->planeCount >= 4U)) {
    emit_hull(geometry.localToWorld, *hull);
  } else if (hull != nullptr) {
    emit_box(geometry.localToWorld, hull->localCenter, hull->localHalfExtents);
  } else {
    emit_box(geometry.localToWorld, math::Vec3(0.0F, 0.0F, 0.0F),
             collider.halfExtents);
  }
}

/// Emits every edge while the mesh is small enough to read as a
/// wireframe; past that, the box around it.
void emit_tri_mesh(const physics::ColliderWorldGeometry &geometry) noexcept {
  constexpr std::size_t kMaxDrawnTriangles = 4096U;
  const physics::TriMeshData *mesh = geometry.triMesh;
  if ((mesh == nullptr) || (mesh->triangle_count() > kMaxDrawnTriangles)) {
    emit_box(geometry.localToWorld, geometry.localCenter,
             geometry.halfExtents);
    return;
  }
  for (std::size_t t = 0U; t < mesh->triangle_count(); ++t) {
    for (std::size_t e = 0U; e < 3U; ++e) {
      emit_segment(geometry.localToWorld, mesh->corner(t, e),
                   mesh->corner(t, (e + 1U) % 3U));
    }
  }
}

/// Emits the box of the conservative world bounds; a heightfield is
/// world-anchored, so these are drawn in world space.
void emit_world_bounds(const physics::ColliderWorldGeometry &geometry) noexcept {
  const math::Vec3 center = math::mul(
      math::add(geometry.worldAabb.min, geometry.worldAabb.max), 0.5F);
  const math::Vec3 halfExtents = math::mul(
      math::sub(geometry.worldAabb.max, geometry.worldAabb.min), 0.5F);
  emit_box(math::Mat4(), center, halfExtents);
}

void emit_shape(const runtime::Collider &collider,
                const physics::ColliderWorldGeometry &geometry) noexcept {
  const math::Mat4 &localToWorld = geometry.localToWorld;
  const math::Vec3 origin(0.0F, 0.0F, 0.0F);
  const float radius = collider.halfExtents.x;
  switch (collider.shape) {
  case runtime::ColliderShape::Sphere:
    emit_circle(localToWorld, {origin, radius, 0, 1});
    emit_circle(localToWorld, {origin, radius, 0, 2});
    emit_circle(localToWorld, {origin, radius, 2, 1});
    break;
  case runtime::ColliderShape::Capsule:
    emit_capsule(localToWorld, radius, collider.halfExtents.y);
    break;
  case runtime::ColliderShape::ConvexHull:
    emit_convex(geometry, collider);
    break;
  case runtime::ColliderShape::Heightfield:
    emit_world_bounds(geometry);
    break;
  case runtime::ColliderShape::TriMesh:
    emit_tri_mesh(geometry);
    break;
  default:
    emit_box(localToWorld, origin, collider.halfExtents);
    break;
  }
}

} // namespace

void draw_collider_gizmo(const runtime::World &world, runtime::Entity entity,
                         float alpha) noexcept {
  const runtime::Collider *collider = world.get_collider_ptr(entity);
  const runtime::WorldTransform *worldTransform =
      world.get_world_transform_read_ptr(entity);
  if ((collider == nullptr) || (worldTransform == nullptr)) {
    return;
  }
  physics::ColliderWorldGeometry geometry{};
  if (runtime::collider_world_geometry(
          world, entity, *collider,
          runtime::interpolated_world_matrix(world, entity, *worldTransform,
                                             alpha),
          &geometry)) {
    emit_shape(*collider, geometry);
  }
}

} // namespace engine::editor

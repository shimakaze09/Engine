// Implements procedural built-in mesh builders for bootstrap content and
// script-spawned primitives.

#include "engine/renderer/mesh_primitives.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>

#include "engine/math/vec3.h"

namespace engine::renderer {

namespace {

constexpr float kPi = 3.14159265359F;

/// Every builder's vertex: (px, py, pz, nx, ny, nz, u, v).
constexpr std::size_t kVertexFloats = 8U;

/// Where the corners of a triangle cut from an image lie on it, in the order
/// they go around the triangle: the ends of the image's bottom edge, then the
/// middle of its top edge.
constexpr float kCutTriangle[3][2] = {{0.0F, 1.0F}, {1.0F, 1.0F}, {0.5F, 0.0F}};

/// Fills a shape's vertex array, which has room for every vertex added, from
/// its start.
struct VertexWriter final {
  float *next = nullptr;

  void add(const math::Vec3 &position, const math::Vec3 &normal, float u,
           float v) noexcept {
    for (const float value : {position.x, position.y, position.z, normal.x,
                              normal.y, normal.z, u, v}) {
      *next = value;
      ++next;
    }
  }
};

/// Fills a shape's index array, which has room for every triangle added, from
/// its start. A triangle's corners go counter-clockwise seen from outside.
struct IndexWriter final {
  std::uint32_t *next = nullptr;

  void add(int a, int b, int c) noexcept {
    for (const int corner : {a, b, c}) {
      *next = static_cast<std::uint32_t>(corner);
      ++next;
    }
  }
};

template <std::size_t VertexFloatCount, std::size_t IndexCount>
bool upload_shape(const float (&verts)[VertexFloatCount],
                  const std::uint32_t (&idx)[IndexCount],
                  GpuMesh *outMesh) noexcept {
  static_assert((VertexFloatCount % kVertexFloats) == 0U, "whole vertices");
  return build_gpu_mesh_from_data(
      verts, static_cast<std::uint32_t>(VertexFloatCount / kVertexFloats), idx,
      static_cast<std::uint32_t>(IndexCount), true, outMesh);
}

/// Without indices each three vertices are a triangle.
template <std::size_t VertexFloatCount>
bool upload_shape(const float (&verts)[VertexFloatCount],
                  GpuMesh *outMesh) noexcept {
  static_assert((VertexFloatCount % (3U * kVertexFloats)) == 0U,
                "whole triangles");
  return build_gpu_mesh_from_data(
      verts, static_cast<std::uint32_t>(VertexFloatCount / kVertexFloats),
      nullptr, 0U, true, outMesh);
}

/// The level direction a column of a round shape faces. Column 0 is at the
/// back, facing -Z; the others go on from there by +X, and column `slices` is
/// column 0 again, so an image laid around the shape has both its edges at
/// the back. `slices` is a multiple of four.
math::Vec3 column_direction(int column, int slices) noexcept {
  const int turned = (column + ((3 * slices) / 4)) % slices;
  const float phi =
      static_cast<float>(turned) * 2.0F * kPi / static_cast<float>(slices);
  return math::Vec3(std::cos(phi), 0.0F, std::sin(phi));
}

/// A level ring of vertices on a round shape of radius kBuiltinSphereRadius.
struct Ring final {
  /// How far the surface faces outward there, and how far up.
  float outward = 1.0F;
  float up = 0.0F;
  /// The height at which the surface would face straight outward.
  float middleY = 0.0F;
  /// How far down an image the ring lies.
  float v = 0.0F;
};

/// Adds the `slices` + 1 vertices of `ring`.
void add_ring(const Ring &ring, int slices, VertexWriter *out) noexcept {
  for (int column = 0; column <= slices; ++column) {
    const math::Vec3 way = column_direction(column, slices);
    const math::Vec3 normal(ring.outward * way.x, ring.up,
                            ring.outward * way.z);
    const math::Vec3 position(normal.x * kBuiltinSphereRadius,
                              (normal.y * kBuiltinSphereRadius) + ring.middleY,
                              normal.z * kBuiltinSphereRadius);
    // Whoever looks at the shape sees the columns go round to the left.
    const float u =
        1.0F - (static_cast<float>(column) / static_cast<float>(slices));
    out->add(position, normal, u, ring.v);
  }
}

/// Joins the shape's first `rings` rings, the highest first, into a surface.
void join_rings(int rings, int slices, IndexWriter *out) noexcept {
  for (int ring = 0; ring < (rings - 1); ++ring) {
    for (int column = 0; column < slices; ++column) {
      const int above = (ring * (slices + 1)) + column;
      const int below = above + slices + 1;
      out->add(above, below + 1, below);
      out->add(above, above + 1, below + 1);
    }
  }
}

} // namespace

bool build_plane_mesh(GpuMesh *outMesh) noexcept {
  // The surface height is the published constant rather than a literal
  // repeated four times, so what an author has to account for when
  // placing on a plane, and what a test asserts against, are one value.
  constexpr float kY = kBuiltinPlaneSurfaceY;
  // clang-format off
  static constexpr float kVerts[] = {
    -5.0F, kY, -5.0F,  0.0F, 1.0F, 0.0F,  0.0F, 0.0F,
    -5.0F, kY,  5.0F,  0.0F, 1.0F, 0.0F,  0.0F, 1.0F,
     5.0F, kY,  5.0F,  0.0F, 1.0F, 0.0F,  1.0F, 1.0F,
     5.0F, kY, -5.0F,  0.0F, 1.0F, 0.0F,  1.0F, 0.0F,
  };
  static constexpr std::uint32_t kIdx[] = { 0, 1, 2,  0, 2, 3 };
  // clang-format on
  return upload_shape(kVerts, kIdx, outMesh);
}

// Unit cube: 4 unique verts per face so normals stay hard-edged.
bool build_cube_mesh(GpuMesh *outMesh) noexcept {
  // clang-format off
  static constexpr float kVerts[] = {
    // +Y face (top), normal (0,+1,0)  — CCW from above
    -0.5F, 0.5F, -0.5F,  0.0F, 1.0F, 0.0F,  0.0F, 0.0F,
    -0.5F, 0.5F,  0.5F,  0.0F, 1.0F, 0.0F,  0.0F, 1.0F,
     0.5F, 0.5F,  0.5F,  0.0F, 1.0F, 0.0F,  1.0F, 1.0F,
     0.5F, 0.5F, -0.5F,  0.0F, 1.0F, 0.0F,  1.0F, 0.0F,
    // -Y face (bottom), normal (0,-1,0)
    -0.5F,-0.5F, -0.5F,  0.0F,-1.0F, 0.0F,  0.0F, 1.0F,
     0.5F,-0.5F, -0.5F,  0.0F,-1.0F, 0.0F,  1.0F, 1.0F,
     0.5F,-0.5F,  0.5F,  0.0F,-1.0F, 0.0F,  1.0F, 0.0F,
    -0.5F,-0.5F,  0.5F,  0.0F,-1.0F, 0.0F,  0.0F, 0.0F,
    // +Z face (front), normal (0,0,+1)
    -0.5F,-0.5F,  0.5F,  0.0F, 0.0F, 1.0F,  0.0F, 1.0F,
     0.5F,-0.5F,  0.5F,  0.0F, 0.0F, 1.0F,  1.0F, 1.0F,
     0.5F, 0.5F,  0.5F,  0.0F, 0.0F, 1.0F,  1.0F, 0.0F,
    -0.5F, 0.5F,  0.5F,  0.0F, 0.0F, 1.0F,  0.0F, 0.0F,
    // -Z face (back), normal (0,0,-1)
     0.5F,-0.5F, -0.5F,  0.0F, 0.0F,-1.0F,  0.0F, 1.0F,
    -0.5F,-0.5F, -0.5F,  0.0F, 0.0F,-1.0F,  1.0F, 1.0F,
    -0.5F, 0.5F, -0.5F,  0.0F, 0.0F,-1.0F,  1.0F, 0.0F,
     0.5F, 0.5F, -0.5F,  0.0F, 0.0F,-1.0F,  0.0F, 0.0F,
    // +X face (right), normal (+1,0,0)
     0.5F,-0.5F,  0.5F,  1.0F, 0.0F, 0.0F,  0.0F, 1.0F,
     0.5F,-0.5F, -0.5F,  1.0F, 0.0F, 0.0F,  1.0F, 1.0F,
     0.5F, 0.5F, -0.5F,  1.0F, 0.0F, 0.0F,  1.0F, 0.0F,
     0.5F, 0.5F,  0.5F,  1.0F, 0.0F, 0.0F,  0.0F, 0.0F,
    // -X face (left), normal (-1,0,0)
    -0.5F,-0.5F, -0.5F, -1.0F, 0.0F, 0.0F,  0.0F, 1.0F,
    -0.5F,-0.5F,  0.5F, -1.0F, 0.0F, 0.0F,  1.0F, 1.0F,
    -0.5F, 0.5F,  0.5F, -1.0F, 0.0F, 0.0F,  1.0F, 0.0F,
    -0.5F, 0.5F, -0.5F, -1.0F, 0.0F, 0.0F,  0.0F, 0.0F,
  };
  static constexpr std::uint32_t kIdx[] = {
     0, 1, 2,  0, 2, 3,   // +Y
     4, 5, 6,  4, 6, 7,   // -Y
     8, 9,10,  8,10,11,   // +Z
    12,13,14, 12,14,15,   // -Z
    16,17,18, 16,18,19,   // +X
    20,21,22, 20,22,23,   // -X
  };
  // clang-format on
  return upload_shape(kVerts, kIdx, outMesh);
}

// UV sphere: rings share verts along the seam column for simple indexing.
bool build_sphere_mesh(GpuMesh *outMesh) noexcept {
  constexpr int kStacks = 12;
  constexpr int kSlices = 24;
  float verts[(kStacks + 1) * (kSlices + 1) * kVertexFloats]{};
  std::uint32_t idx[kStacks * kSlices * 6]{};

  VertexWriter vertices{verts};
  for (int stack = 0; stack <= kStacks; ++stack) {
    const float down = static_cast<float>(stack) / static_cast<float>(kStacks);
    const float theta = down * kPi;
    add_ring({std::sin(theta), std::cos(theta), 0.0F, down}, kSlices,
             &vertices);
  }
  IndexWriter indices{idx};
  join_rings(kStacks + 1, kSlices, &indices);
  return upload_shape(verts, idx, outMesh);
}

namespace {

constexpr float kCylinderHalfHeight = 0.5F;

/// Adds an end of the cylinder, the top one with `up` 1 and the bottom one
/// with -1: its middle, then a vertex of its rim for each column. It shows
/// the circle an image holds, laid as on the top or bottom of the cube.
void add_cylinder_end(float up, int slices, VertexWriter *out) noexcept {
  const math::Vec3 normal(0.0F, up, 0.0F);
  const math::Vec3 middle = math::mul(normal, kCylinderHalfHeight);
  out->add(middle, normal, 0.5F, 0.5F);
  for (int column = 0; column < slices; ++column) {
    const math::Vec3 rim =
        math::add(middle, math::mul(column_direction(column, slices),
                                    kBuiltinSphereRadius));
    out->add(rim, normal, 0.5F + rim.x, 0.5F + (up * rim.z));
  }
}

/// Joins an end whose middle is vertex `middle`.
void join_cylinder_end(int middle, bool top, int slices,
                       IndexWriter *out) noexcept {
  for (int column = 0; column < slices; ++column) {
    const int rim = middle + 1 + column;
    const int next = middle + 1 + ((column + 1) % slices);
    out->add(middle, top ? next : rim, top ? rim : next);
  }
}

} // namespace

// Cylinder: separate ring and cap verts so side/cap normals stay distinct.
bool build_cylinder_mesh(GpuMesh *outMesh) noexcept {
  constexpr int kSlices = 24;
  constexpr int kSideVerts = 2 * (kSlices + 1);
  constexpr int kEndVerts = kSlices + 1;
  float verts[(kSideVerts + (2 * kEndVerts)) * kVertexFloats]{};
  std::uint32_t idx[(kSlices * 6) + (2 * kSlices * 3)]{};

  VertexWriter vertices{verts};
  add_ring({1.0F, 0.0F, kCylinderHalfHeight, 0.0F}, kSlices, &vertices);
  add_ring({1.0F, 0.0F, -kCylinderHalfHeight, 1.0F}, kSlices, &vertices);
  add_cylinder_end(1.0F, kSlices, &vertices);
  add_cylinder_end(-1.0F, kSlices, &vertices);

  IndexWriter indices{idx};
  join_rings(2, kSlices, &indices);
  join_cylinder_end(kSideVerts, true, kSlices, &indices);
  join_cylinder_end(kSideVerts + kEndVerts, false, kSlices, &indices);
  return upload_shape(verts, idx, outMesh);
}

// Capsule: two hemisphere stacks offset by the half body height.
bool build_capsule_mesh(GpuMesh *outMesh) noexcept {
  constexpr int kHemiStacks = 8;
  constexpr int kRings = (kHemiStacks * 2) + 1;
  constexpr int kSlices = 16;
  constexpr float kHalfBodyH = 0.5F;
  // An image runs evenly down the surface: half a circle in all, and the
  // body between its quarters.
  constexpr float kWayDown = (kBuiltinSphereRadius * kPi) + (2.0F * kHalfBodyH);
  float verts[kRings * (kSlices + 1) * kVertexFloats]{};
  std::uint32_t idx[(kRings - 1) * kSlices * 6]{};

  VertexWriter vertices{verts};
  for (int ring = 0; ring < kRings; ++ring) {
    const bool upper = ring <= kHemiStacks;
    const float theta =
        static_cast<float>(ring) * kPi / static_cast<float>(kRings - 1);
    const float down =
        (kBuiltinSphereRadius * theta) + (upper ? 0.0F : (2.0F * kHalfBodyH));
    add_ring({std::sin(theta), std::cos(theta),
              upper ? kHalfBodyH : -kHalfBodyH, down / kWayDown},
             kSlices, &vertices);
  }
  IndexWriter indices{idx};
  join_rings(kRings, kSlices, &indices);
  return upload_shape(verts, idx, outMesh);
}

std::size_t fill_pyramid_vertices(float *outVerts,
                                  std::size_t capacity) noexcept {
  constexpr std::size_t kFloatCount = 72U;
  if ((outVerts == nullptr) || (capacity < kFloatCount)) {
    return 0U;
  }

  constexpr float kBaseZBack = -0.288675F;
  constexpr float kBaseZFront = 0.577350F;
  const math::Vec3 apex(0.0F, 0.5F, 0.0F);
  const math::Vec3 b0(-0.5F, -0.5F, kBaseZBack);
  const math::Vec3 b1(0.5F, -0.5F, kBaseZBack);
  const math::Vec3 b2(0.0F, -0.5F, kBaseZFront);

  int vi = 0;
  const auto addFace = [&](const math::Vec3 &p0, const math::Vec3 &p1,
                           const math::Vec3 &p2) {
    const math::Vec3 normal =
        math::normalize(math::cross(math::sub(p1, p0), math::sub(p2, p0)));
    for (const math::Vec3 &p : {p0, p1, p2}) {
      outVerts[vi++] = p.x;
      outVerts[vi++] = p.y;
      outVerts[vi++] = p.z;
      outVerts[vi++] = normal.x;
      outVerts[vi++] = normal.y;
      outVerts[vi++] = normal.z;
    }
  };

  addFace(b0, b1, b2);
  addFace(b0, apex, b1);
  addFace(b1, apex, b2);
  addFace(b2, apex, b0);
  return kFloatCount;
}

bool build_pyramid_mesh(GpuMesh *outMesh) noexcept {
  constexpr std::size_t kCorners = 12U;
  float shape[kCorners * 6U]{};
  if (fill_pyramid_vertices(shape, std::size(shape)) != std::size(shape)) {
    return false;
  }
  float verts[kCorners * kVertexFloats]{};
  VertexWriter vertices{verts};
  for (std::size_t corner = 0U; corner < kCorners; ++corner) {
    // A side's corners start one further round than the bottom's: with the
    // right end of its lower edge, before the apex.
    const std::size_t turned = (corner < 3U) ? corner : (corner + 1U);
    const float *uv = kCutTriangle[turned % 3U];
    const float *at = shape + (corner * 6U);
    vertices.add(math::Vec3(at[0], at[1], at[2]),
                 math::Vec3(at[3], at[4], at[5]), uv[0], uv[1]);
  }
  return upload_shape(verts, outMesh);
}

// Grass tuft: blades fan outward from the root so the silhouette reads as
// grass from every angle; each blade is emitted twice with opposite winding
// so face culling never hides its back.
bool build_grass_tuft_mesh(GpuMesh *outMesh) noexcept {
  constexpr int kBlades = 7;
  constexpr float kTwoPi = 6.28318530718F;
  constexpr float kRootRadius = 0.05F;
  constexpr float kHalfWidth = 0.035F;
  constexpr float kHeights[kBlades] = {0.46F, 0.55F, 0.40F, 0.52F,
                                       0.44F, 0.58F, 0.48F};
  constexpr float kLeans[kBlades] = {0.16F, 0.10F, 0.20F, 0.13F,
                                     0.22F, 0.09F, 0.18F};

  float verts[kBlades * 2 * 3 * kVertexFloats]{};
  VertexWriter vertices{verts};
  const auto addFace = [&](const math::Vec3 &p0, const math::Vec3 &p1,
                           const math::Vec3 &p2) {
    const math::Vec3 normal =
        math::normalize(math::cross(math::sub(p1, p0), math::sub(p2, p0)));
    vertices.add(p0, normal, kCutTriangle[0][0], kCutTriangle[0][1]);
    vertices.add(p1, normal, kCutTriangle[1][0], kCutTriangle[1][1]);
    vertices.add(p2, normal, kCutTriangle[2][0], kCutTriangle[2][1]);
  };

  for (int blade = 0; blade < kBlades; ++blade) {
    const float angle =
        (kTwoPi * static_cast<float>(blade)) / static_cast<float>(kBlades) +
        0.35F * static_cast<float>(blade % 3);
    const float dirX = std::cos(angle);
    const float dirZ = std::sin(angle);
    const float tanX = -dirZ;
    const float tanZ = dirX;

    const math::Vec3 baseA(dirX * kRootRadius - tanX * kHalfWidth, 0.0F,
                           dirZ * kRootRadius - tanZ * kHalfWidth);
    const math::Vec3 baseB(dirX * kRootRadius + tanX * kHalfWidth, 0.0F,
                           dirZ * kRootRadius + tanZ * kHalfWidth);
    const math::Vec3 tip(dirX * (kRootRadius + kLeans[blade]),
                         kHeights[blade],
                         dirZ * (kRootRadius + kLeans[blade]));

    addFace(baseA, baseB, tip);
    addFace(baseB, baseA, tip);
  }

  return upload_shape(verts, outMesh);
}

} // namespace engine::renderer

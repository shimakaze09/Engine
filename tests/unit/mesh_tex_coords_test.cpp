// Verifies the texture coordinates of the meshes the renderer uploads
// (#1666). Every built-in shape, made by its production builder on a
// recording device, lays an image out as mesh_primitives.h says: whole,
// upright and never mirrored. A mesh its author gave no coordinates goes up
// with (0, 0) at every vertex, since the device feeds a shader the positions
// in place of a coordinate that is not there, and a texture then shows as
// stripes.

#include "engine/math/vec3.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/mesh_primitives.h"
#include "engine/renderer/render_device.h"

#include "../fake_render_device.h"
#include "../test_harness.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

namespace r = engine::renderer;
using engine::math::Vec3;
using engine::tests::TestContext;

constexpr float kPi = 3.14159265359F;
/// For the round shapes: an angle, its sine and cosine in the builder and the
/// arctangent here each round to a float, some 1e-7 of a turn a time.
constexpr float kTolerance = 2.0e-6F;

/// What the device was last given to draw from.
struct Upload final {
  std::vector<float> vertices;
  std::vector<std::uint32_t> indices;
  r::VertexLayout layout{};
};
Upload g_upload{};

r::DeviceBufferHandle record_buffer(const r::BufferDesc &desc) noexcept {
  const auto bytes = static_cast<std::size_t>(desc.sizeBytes);
  if (desc.usage == r::BufferUsage::Index) {
    g_upload.indices.resize(bytes / sizeof(std::uint32_t));
    std::memcpy(g_upload.indices.data(), desc.data, bytes);
  } else {
    g_upload.vertices.resize(bytes / sizeof(float));
    std::memcpy(g_upload.vertices.data(), desc.data, bytes);
  }
  return engine::tests::fake::create_buffer(desc);
}

r::DeviceGeometryHandle record_geometry(const r::GeometryDesc &desc) noexcept {
  g_upload.layout = desc.layout;
  return engine::tests::fake::create_geometry(desc);
}

/// A device that has been given nothing yet.
void reset_device() noexcept {
  engine::tests::reset_fake_device();
  r::RenderDevice &device = engine::tests::fake_device();
  device.create_buffer = &record_buffer;
  device.destroy_buffer = &engine::tests::fake::destroy_buffer;
  device.create_geometry = &record_geometry;
  device.destroy_geometry = &engine::tests::fake::destroy_geometry;
  g_upload.vertices.clear();
  g_upload.indices.clear();
  g_upload.layout.strideBytes = 0;
  g_upload.layout.attributeCount = 0U;
}

/// The float of a vertex at which the uploaded layout puts `semantic`, of
/// `components` floats; -1 when it holds no such thing.
int float_offset(r::VertexSemantic semantic, int components) noexcept {
  for (std::size_t i = 0U; i < g_upload.layout.attributeCount; ++i) {
    const r::VertexAttribute &attribute = g_upload.layout.attributes[i];
    if ((attribute.semantic == semantic) &&
        (attribute.componentCount == components)) {
      return attribute.offsetBytes / static_cast<int>(sizeof(float));
    }
  }
  return -1;
}

struct Vertex final {
  Vec3 position{};
  Vec3 normal{};
  float u = 0.0F;
  float v = 0.0F;
};
using Triangle = std::array<Vertex, 3U>;

/// The uploaded vertices, read as their layout says; none when it gives them
/// no texture coordinate.
std::vector<Vertex> uploaded_vertices() {
  std::vector<Vertex> vertices;
  const int uv = float_offset(r::VertexSemantic::TexCoord0, 2);
  const std::size_t stride =
      static_cast<std::size_t>(g_upload.layout.strideBytes) / sizeof(float);
  if ((uv < 0) || (stride == 0U)) {
    return vertices;
  }
  const std::size_t count = g_upload.vertices.size() / stride;
  vertices.reserve(count);
  for (std::size_t i = 0U; i < count; ++i) {
    const float *at = g_upload.vertices.data() + (i * stride);
    vertices.push_back({Vec3(at[0], at[1], at[2]), Vec3(at[3], at[4], at[5]),
                        at[uv], at[uv + 1]});
  }
  return vertices;
}

/// The triangles `vertices`, none or all that were uploaded, make: by the
/// uploaded indices or, without any, each three in turn.
std::vector<Triangle> triangles_of(const std::vector<Vertex> &vertices) {
  if (vertices.empty()) {
    return {};
  }
  std::vector<std::uint32_t> corners = g_upload.indices;
  if (corners.empty()) {
    for (std::uint32_t i = 0U; i < vertices.size(); ++i) {
      corners.push_back(i);
    }
  }
  std::vector<Triangle> triangles;
  triangles.reserve(corners.size() / 3U);
  for (std::size_t i = 0U; (i + 3U) <= corners.size(); i += 3U) {
    triangles.push_back({vertices[corners[i]], vertices[corners[i + 1U]],
                         vertices[corners[i + 2U]]});
  }
  return triangles;
}

// Whether a vertex of each shape lies where the shape puts it on the image,
// (0, 0) being its top left corner.

bool near(float a, float b) noexcept { return std::fabs(a - b) <= kTolerance; }

/// The whole image over ten metres, its top at -Z.
bool on_plane(const Vertex &at) noexcept {
  return (at.u == ((at.position.x / 10.0F) + 0.5F)) &&
         (at.v == ((at.position.z / 10.0F) + 0.5F));
}

/// The whole image over a metre; its top is at -Z on a face that looks up and
/// at +Z on one that looks down.
bool on_level_face(const Vertex &at) noexcept {
  return near(at.u, 0.5F + at.position.x) &&
         near(at.v, 0.5F + (at.normal.y * at.position.z));
}

/// On the sides the image stands upright, its left edge to the left of
/// whoever looks at the face.
bool on_cube(const Vertex &at) noexcept {
  const Vec3 &p = at.position;
  const Vec3 &n = at.normal;
  return (n.y != 0.0F) ? on_level_face(at)
                       : ((at.u == (0.5F + (n.z * p.x) - (n.x * p.z))) &&
                          (at.v == (0.5F - p.y)));
}

/// Once around a shape: the middle of the image at +Z, its right half on the
/// +X side, and its edges meeting at -Z, where either is right. A pole faces
/// no way around.
bool goes_around(const Vertex &at) noexcept {
  const Vec3 &n = at.normal;
  const float u = 0.5F + (std::atan2(n.x, n.z) / (2.0F * kPi));
  return (std::hypot(n.x, n.z) < 1.0e-6F) || near(at.u, u) ||
         near(std::fabs(at.u - u), 1.0F);
}

/// How far down from straight up a vertex faces, in radians.
float angle_down(const Vertex &at) noexcept {
  return std::atan2(std::hypot(at.normal.x, at.normal.z), at.normal.y);
}

bool on_sphere(const Vertex &at) noexcept {
  return goes_around(at) && near(at.v, angle_down(at) / kPi);
}

/// Around its side, and on each end what the cube's ends show there.
bool on_cylinder(const Vertex &at) noexcept {
  return (at.normal.y != 0.0F)
             ? on_level_face(at)
             : (goes_around(at) && (at.v == (0.5F - at.position.y)));
}

/// Evenly down the surface: a quarter circle of radius 0.5, a metre of body
/// and another quarter circle.
bool on_capsule(const Vertex &at) noexcept {
  const float body = (at.position.y < 0.0F) ? 1.0F : 0.0F;
  const float down = (0.5F * angle_down(at)) + body;
  return goes_around(at) && near(at.v, down / ((0.5F * kPi) + 1.0F));
}

/// A corner of a triangle cut from the image: `tip` is the middle of its top
/// edge, any other an end of its bottom edge.
bool on_cut_triangle(const Vertex &at, bool tip) noexcept {
  return tip ? ((at.u == 0.5F) && (at.v == 0.0F))
             : (((at.u == 0.0F) || (at.u == 1.0F)) && (at.v == 1.0F));
}

/// Each side has its tip at the apex, the bottom at its corner toward +Z.
bool on_pyramid(const Vertex &at) noexcept {
  const bool bottom = at.normal.y < -0.9F;
  return on_cut_triangle(at, bottom ? (at.position.z > 0.0F)
                                    : (at.position.y > 0.0F));
}

bool on_grass(const Vertex &at) noexcept {
  return on_cut_triangle(at, at.position.y > 0.0F);
}

struct Shape final {
  const char *name;
  bool (*build)(r::GpuMesh *) noexcept;
  bool (*lies_right)(const Vertex &) noexcept;
};
constexpr std::array<Shape, 7U> kShapes = {{
    {"plane", &r::build_plane_mesh, &on_plane},
    {"cube", &r::build_cube_mesh, &on_cube},
    {"sphere", &r::build_sphere_mesh, &on_sphere},
    {"cylinder", &r::build_cylinder_mesh, &on_cylinder},
    {"capsule", &r::build_capsule_mesh, &on_capsule},
    {"pyramid", &r::build_pyramid_mesh, &on_pyramid},
    {"grass tuft", &r::build_grass_tuft_mesh, &on_grass},
}};

/// Which way a triangle faces, by the order of its corners, as long as twice
/// its area.
Vec3 facing(const Triangle &corners) noexcept {
  return engine::math::cross(
      engine::math::sub(corners[1].position, corners[0].position),
      engine::math::sub(corners[2].position, corners[0].position));
}

/// Twice the area a triangle takes of the image, below zero where whoever
/// looks at the triangle sees the image the right way round: the corners go
/// counter-clockwise for them, and v grows downward.
float image_area(const Triangle &corners) noexcept {
  const float u1 = corners[1].u - corners[0].u;
  const float v1 = corners[1].v - corners[0].v;
  const float u2 = corners[2].u - corners[0].u;
  const float v2 = corners[2].v - corners[0].v;
  return (u1 * v2) - (u2 * v1);
}

void check_shape(TestContext &test, const Shape &shape) {
  const auto check = [&](bool passed, const char *what) {
    test.check(passed, (std::string("the ") + shape.name + what).c_str());
  };
  reset_device();
  r::GpuMesh mesh{};
  check(shape.build(&mesh), " is made");
  const std::vector<Vertex> vertices = uploaded_vertices();
  check(!vertices.empty(), " has texture coordinates");
  check(std::all_of(vertices.begin(), vertices.end(),
                    [](const Vertex &at) {
                      return (at.u >= 0.0F) && (at.u <= 1.0F) &&
                             (at.v >= 0.0F) && (at.v <= 1.0F);
                    }),
        " shows the image once and nothing beside it");
  check(std::all_of(vertices.begin(), vertices.end(), shape.lies_right),
        " lays the image as it says");
  bool outward = true;
  bool readable = true;
  for (const Triangle &corners : triangles_of(vertices)) {
    const Vec3 way = facing(corners);
    // Half the triangles of a row that ends in a pole have no area.
    if (engine::math::length(way) < 1.0e-6F) {
      continue;
    }
    outward = outward && (engine::math::dot(way, corners[0].normal) > 0.0F);
    // The least any triangle takes is a cell of the capsule's grid, a
    // sixteenth of the image by a twenty-sixth.
    readable = readable && (image_area(corners) < -1.0e-3F);
  }
  check(outward, " faces outward");
  check(readable, " neither mirrors the image nor pulls it to a line");
}

/// The bytes the mesh says it takes are those the device was given.
bool counts_its_bytes(const r::GpuMesh &mesh) noexcept {
  return r::gpu_mesh_payload_bytes(mesh) ==
         ((g_upload.vertices.size() * sizeof(float)) +
          (g_upload.indices.size() * sizeof(std::uint32_t)));
}

/// A mesh of positions and normals alone, built from memory.
void check_bare_mesh(TestContext &test) {
  const float given[18] = {1.0F,  2.0F,  3.0F,  4.0F,  5.0F,  6.0F,
                           7.0F,  8.0F,  9.0F,  10.0F, 11.0F, 12.0F,
                           13.0F, 14.0F, 15.0F, 16.0F, 17.0F, 18.0F};
  const std::uint32_t indices[3] = {0U, 1U, 2U};
  reset_device();
  r::GpuMesh mesh{};
  test.check(r::build_gpu_mesh_from_data(given, 3U, indices, 3U, false, &mesh),
             "a mesh without texture coordinates goes up");
  const std::vector<Vertex> seen = uploaded_vertices();
  bool kept = seen.size() == 3U;
  bool corner = kept;
  for (std::size_t i = 0U; i < seen.size(); ++i) {
    const float *vertex = given + (i * 6U);
    kept = kept && (seen[i].position.x == vertex[0]) &&
           (seen[i].position.y == vertex[1]) &&
           (seen[i].position.z == vertex[2]) &&
           (seen[i].normal.x == vertex[3]) && (seen[i].normal.y == vertex[4]) &&
           (seen[i].normal.z == vertex[5]);
    corner = corner && (seen[i].u == 0.0F) && (seen[i].v == 0.0F);
  }
  test.check(corner, "with the image's corner at every vertex");
  test.check(kept, "and its own positions and normals");
  test.check(counts_its_bytes(mesh), "and counts the bytes that takes");
}

/// A mesh with a second UV set and vertex colours but no first set, as a
/// cooked file may hold.
void check_mesh_without_first_set(TestContext &test) {
  constexpr std::size_t kStride = 12U;
  r::CpuMeshData data{};
  data.vertexCount = 2U;
  data.strideFloats = kStride;
  data.hasUV1 = true;
  data.hasColor = true;
  if (!data.vertices.allocate(2U * kStride)) {
    test.fail("memory for two vertices");
    return;
  }
  for (std::size_t i = 0U; i < data.vertices.size(); ++i) {
    data.vertices[i] = static_cast<float>(i + 1U);
  }
  reset_device();
  r::GpuMesh mesh{};
  test.check(r::upload_mesh_data_to_gpu(data, &mesh),
             "a mesh with only a second UV set goes up");
  std::vector<float> want;
  for (std::size_t i = 0U; i < data.vertices.size(); ++i) {
    if ((i % kStride) == 6U) {
      want.insert(want.end(), {0.0F, 0.0F});
    }
    want.push_back(data.vertices[i]);
  }
  test.check(g_upload.vertices == want,
             "with (0, 0) between its normals and that set");
  test.check((float_offset(r::VertexSemantic::TexCoord0, 2) == 6) &&
                 (float_offset(r::VertexSemantic::TexCoord1, 2) == 8) &&
                 (float_offset(r::VertexSemantic::Color, 4) == 10) &&
                 (g_upload.layout.strideBytes == 56),
             "each where its layout says");
  test.check(counts_its_bytes(mesh), "and counts the bytes that takes, too");
}

/// A mesh with coordinates of its own keeps them.
void check_mesh_with_coordinates(TestContext &test) {
  const std::vector<float> given = {1.0F,  2.0F,  3.0F,  4.0F,  5.0F,  6.0F,
                                    7.0F,  8.0F,  9.0F,  10.0F, 11.0F, 12.0F,
                                    13.0F, 14.0F, 15.0F, 16.0F};
  reset_device();
  r::GpuMesh mesh{};
  test.check(
      r::build_gpu_mesh_from_data(given.data(), 2U, nullptr, 0U, true, &mesh) &&
          (g_upload.vertices == given) &&
          (float_offset(r::VertexSemantic::TexCoord0, 2) == 6) &&
          counts_its_bytes(mesh),
      "a mesh with texture coordinates goes up as it is");
}

} // namespace

int main() {
  TestContext test{};
  for (const Shape &shape : kShapes) {
    check_shape(test, shape);
  }
  check_bare_mesh(test);
  check_mesh_without_first_set(test);
  check_mesh_with_coordinates(test);
  return test.finish("mesh_tex_coords_test");
}

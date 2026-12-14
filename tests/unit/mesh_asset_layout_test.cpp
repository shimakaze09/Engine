// Verifies the cooked mesh layout's one owner (core/mesh_asset.h): v1 to
// v3 are the layouts of their streams, every optional stream follows in
// order, the version a mesh needs is the oldest that holds it, and a
// section table is accepted only when it tiles the indices.

#include "engine/core/mesh_asset.h"

#include <array>
#include <cstdio>

namespace {

namespace c = engine::core;

int g_failures = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// EXPECTATION: the legacy versions' strides and offsets are their
/// streams' layouts: 6, 8, and 16 floats with joints at 8, weights at 12.
void check_legacy_layouts() noexcept {
  const c::MeshVertexLayout v1 =
      c::mesh_vertex_layout(c::mesh_legacy_streams(c::kMeshAssetVersion));
  const c::MeshVertexLayout v2 =
      c::mesh_vertex_layout(c::mesh_legacy_streams(c::kMeshAssetVersion2));
  const c::MeshVertexLayout v3 =
      c::mesh_vertex_layout(c::mesh_legacy_streams(c::kMeshAssetVersion3));
  expect((v1.strideFloats == 6U) && (v1.texCoord0 == c::kMeshStreamAbsent),
         "v1 is position and normal");
  expect((v2.strideFloats == 8U) && (v2.texCoord0 == 6U),
         "v2 adds a UV set at 6");
  expect((v3.strideFloats == 16U) && (v3.texCoord0 == 6U) &&
             (v3.joints == 8U) && (v3.weights == 12U),
         "v3 puts joints at 8 and weights at 12");
  expect(c::mesh_legacy_streams(c::kMeshAssetVersion4) == c::kMeshStreamAbsent,
         "v4 names no fixed layout");
}

/// EXPECTATION: the optional streams follow texcoord 0 in order.
void check_stream_order() noexcept {
  const c::MeshVertexLayout every = c::mesh_vertex_layout(c::kMeshStreamMask);
  expect((every.texCoord0 == 6U) && (every.texCoord1 == 8U) &&
             (every.color == 10U) && (every.joints == 14U) &&
             (every.weights == 18U) && (every.strideFloats == 22U),
         "texcoord 0, texcoord 1, colour, joints, weights");
  const c::MeshVertexLayout colour = c::mesh_vertex_layout(c::kMeshStreamColor);
  expect((colour.color == 6U) && (colour.strideFloats == 10U),
         "a lone colour follows the normal");
}

/// EXPECTATION: a mesh is written in the oldest version that holds it.
void check_file_version() noexcept {
  expect(c::mesh_file_version(0U, 1U) == c::kMeshAssetVersion, "bare is v1");
  expect(c::mesh_file_version(c::kMeshStreamTexCoord0, 1U) ==
             c::kMeshAssetVersion2,
         "UVs are v2");
  expect(c::mesh_file_version(c::kMeshStreamTexCoord0 | c::kMeshStreamSkin,
                              1U) == c::kMeshAssetVersion3,
         "a skin is v3");
  expect(c::mesh_file_version(c::kMeshStreamTexCoord0 | c::kMeshStreamColor,
                              1U) == c::kMeshAssetVersion4,
         "a colour needs v4");
  expect(c::mesh_file_version(c::kMeshStreamTexCoord0, 2U) ==
             c::kMeshAssetVersion4,
         "two sections need v4");
  expect(!c::mesh_streams_valid(c::kMeshStreamSkin) &&
             !c::mesh_streams_valid(1U << 4U) &&
             c::mesh_streams_valid(c::kMeshStreamMask),
         "a skin needs texcoord 0 and only known streams are valid");
}

/// EXPECTATION: sections tile the indices in order, none empty, and an
/// index-less mesh is one section of none.
void check_section_tiling() noexcept {
  const std::array<c::MeshAssetSection, 2U> tiled = {
      c::MeshAssetSection{0U, 6U, 1U}, c::MeshAssetSection{6U, 3U, 0U}};
  expect(c::mesh_sections_tile(tiled.data(), 2U, 9U), "two runs tile 9");
  expect(!c::mesh_sections_tile(tiled.data(), 2U, 10U),
         "a run short of the end does not");
  expect(!c::mesh_sections_tile(tiled.data(), 1U, 9U),
         "one run of 6 does not tile 9");
  const std::array<c::MeshAssetSection, 2U> swapped = {tiled[1], tiled[0]};
  expect(!c::mesh_sections_tile(swapped.data(), 2U, 9U),
         "runs out of order do not");
  const std::array<c::MeshAssetSection, 2U> empty = {
      c::MeshAssetSection{0U, 0U, 0U}, c::MeshAssetSection{0U, 9U, 1U}};
  expect(!c::mesh_sections_tile(empty.data(), 2U, 9U), "an empty run does not");
  const c::MeshAssetSection none{0U, 0U, 0U};
  expect(c::mesh_sections_tile(&none, 1U, 0U) &&
             !c::mesh_sections_tile(empty.data(), 2U, 0U),
         "an index-less mesh is one section of none");
  expect(!c::mesh_sections_tile(tiled.data(), 0U, 0U) &&
             !c::mesh_sections_tile(nullptr, 1U, 0U),
         "no sections is not a tiling");
}

} // namespace

/// Runs this executable or test program.
int main() {
  check_legacy_layouts();
  check_stream_order();
  check_file_version();
  check_section_tiling();
  if (g_failures != 0) {
    std::fprintf(stderr, "mesh_asset_layout: %d failure(s)\n", g_failures);
    return 1;
  }
  std::puts("mesh_asset_layout: all checks passed");
  return 0;
}

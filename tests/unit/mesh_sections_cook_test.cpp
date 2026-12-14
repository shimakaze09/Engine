// Verifies the packer's combining of one glTF mesh's primitives into a
// mesh of sections: every vertex takes the union of the parts' streams (a
// part without UVs gets zeros there, one without colours white), each
// part's indices are offset past the vertices before it (a part without
// indices draws its vertices in order), each part is one section with its
// slot, and the written file is a v4 mesh holding that section table.
// Parts that cannot share a mesh are refused, as is a section table that
// does not tile the indices, and the cookmeta's layout name lists the
// streams in their interleaved order.

#include "packer_shared.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include "engine/core/mesh_asset.h"

namespace {

using engine::core::MeshAssetSection;

constexpr const char *kMeshPath = "mesh_sections_cook_test.mesh";

int g_failures = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// A part of three vertices at x = `base` + 0, 1, 2 with normal +Z and
/// the streams the flags give: UV (0.1 * i, 0.2) and colour (0.5, 0.25,
/// 0.125, 0.75).
PrimitiveData part(float base, bool uvs, bool colour,
                   std::vector<std::uint32_t> indices) {
  PrimitiveData data{};
  data.hasUVs = uvs;
  data.hasColor = colour;
  data.indices = std::move(indices);
  for (int i = 0; i < 3; ++i) {
    const float x = base + static_cast<float>(i);
    data.interleavedVertices.insert(data.interleavedVertices.end(),
                                    {x, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F});
    if (uvs) {
      data.interleavedVertices.insert(data.interleavedVertices.end(),
                                      {0.1F * static_cast<float>(i), 0.2F});
    }
    if (colour) {
      data.interleavedVertices.insert(data.interleavedVertices.end(),
                                      {0.5F, 0.25F, 0.125F, 0.75F});
    }
  }
  return data;
}

/// The three parts the checks combine: UVs with indices, colour without
/// indices, and a bare part with indices that reuses the first slot.
std::vector<PrimitiveData> three_parts() {
  std::vector<PrimitiveData> parts{};
  parts.push_back(part(0.0F, true, false, {2U, 1U, 0U}));
  parts.push_back(part(10.0F, false, true, {}));
  parts.push_back(part(20.0F, false, false, {0U, 2U, 1U}));
  return parts;
}

bool sections_equal(const std::vector<MeshAssetSection> &a,
                    const std::vector<MeshAssetSection> &b) noexcept {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t i = 0U; i < a.size(); ++i) {
    if ((a[i].firstIndex != b[i].firstIndex) ||
        (a[i].indexCount != b[i].indexCount) ||
        (a[i].materialSlot != b[i].materialSlot)) {
      return false;
    }
  }
  return true;
}

/// EXPECTATION: the parts combine into one vertex buffer of the union
/// layout, offset indices and one section per part.
void check_combine() {
  PrimitiveData combined{};
  expect(combine_primitives(three_parts(), {0U, 1U, 0U}, &combined),
         "three parts combine");
  const engine::core::MeshVertexLayout layout =
      engine::core::mesh_vertex_layout(primitive_streams(combined));
  expect(combined.hasUVs && combined.hasColor && !combined.hasUV1 &&
             !combined.hasSkin && (layout.strideFloats == 12U),
         "the layout is the union: position, normal, UV and colour");
  expect(combined.interleavedVertices.size() == 9U * 12U,
         "every part's vertices, nine of twelve floats");
  const float *uvVertex = combined.interleavedVertices.data() + (1U * 12U);
  expect((uvVertex[0] == 1.0F) && (uvVertex[5] == 1.0F) &&
             (uvVertex[layout.texCoord0] == 0.1F) &&
             (uvVertex[layout.texCoord0 + 1U] == 0.2F),
         "a part's own streams keep their values");
  expect((uvVertex[layout.color] == 1.0F) &&
             (uvVertex[layout.color + 1U] == 1.0F) &&
             (uvVertex[layout.color + 2U] == 1.0F) &&
             (uvVertex[layout.color + 3U] == 1.0F),
         "a part without colours is white");
  const float *colourVertex = combined.interleavedVertices.data() + (4U * 12U);
  expect((colourVertex[0] == 11.0F) &&
             (colourVertex[layout.texCoord0] == 0.0F) &&
             (colourVertex[layout.texCoord0 + 1U] == 0.0F) &&
             (colourVertex[layout.color] == 0.5F) &&
             (colourVertex[layout.color + 3U] == 0.75F),
         "a part without UVs gets zeros there and keeps its colour");
  expect(combined.indices ==
             std::vector<std::uint32_t>{2U, 1U, 0U, 3U, 4U, 5U, 6U, 8U, 7U},
         "indices are offset past the parts before; none draws in order");
  expect(sections_equal(combined.sections,
                        {{0U, 3U, 0U}, {3U, 3U, 1U}, {6U, 3U, 0U}}),
         "one section per part, in order, with its slot");
  expect(section_count(combined) == 3U, "three sections");
}

/// The section table of the mesh file at kMeshPath, or empty when it is
/// not a v4 file of `vertices` vertices of `strideFloats` floats.
std::vector<MeshAssetSection> written_sections(std::uint32_t vertices,
                                               std::uint32_t strideFloats) {
  std::vector<std::uint8_t> bytes(4096U);
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, kMeshPath, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(kMeshPath, "rb");
#endif
  if (file == nullptr) {
    return {};
  }
  bytes.resize(std::fread(bytes.data(), 1U, bytes.size(), file));
  std::fclose(file);
  engine::core::MeshAssetHeader header{};
  engine::core::MeshAssetStreams block{};
  if (bytes.size() < sizeof(header) + sizeof(block)) {
    return {};
  }
  std::memcpy(&header, bytes.data(), sizeof(header));
  std::memcpy(&block, bytes.data() + sizeof(header), sizeof(block));
  const std::size_t expected =
      sizeof(header) + sizeof(block) +
      (block.sectionCount * sizeof(MeshAssetSection)) +
      (static_cast<std::size_t>(vertices) * strideFloats * sizeof(float)) +
      (header.indexCount * sizeof(std::uint32_t));
  if ((header.version != engine::core::kMeshAssetVersion4) ||
      (header.vertexCount != vertices) || (bytes.size() != expected)) {
    return {};
  }
  std::vector<MeshAssetSection> sections(block.sectionCount);
  std::memcpy(sections.data(), bytes.data() + sizeof(header) + sizeof(block),
              sections.size() * sizeof(MeshAssetSection));
  return sections;
}

/// EXPECTATION: the combined mesh writes a v4 file holding its section
/// table; a table that does not tile the indices is refused.
void check_written_sections() {
  PrimitiveData combined{};
  expect(combine_primitives(three_parts(), {0U, 1U, 0U}, &combined) &&
             write_mesh_file(kMeshPath, combined),
         "the combined mesh writes");
  expect(sections_equal(written_sections(9U, 12U),
                        {{0U, 3U, 0U}, {3U, 3U, 1U}, {6U, 3U, 0U}}),
         "the file is v4 with the three sections");
  PrimitiveData gapped = part(0.0F, false, false, {0U, 1U, 2U});
  gapped.sections = {{0U, 2U, 0U}};
  expect(!write_mesh_file(kMeshPath, gapped),
         "sections that leave an index uncovered are refused");
  PrimitiveData overlapping = part(0.0F, false, false, {0U, 1U, 2U});
  overlapping.sections = {{0U, 3U, 0U}, {2U, 1U, 1U}};
  expect(!write_mesh_file(kMeshPath, overlapping),
         "sections that run past the indices are refused");
}

/// EXPECTATION: parts that cannot share a mesh are refused.
void check_refusals() {
  PrimitiveData out{};
  expect(!combine_primitives({}, {}, &out), "no parts are refused");
  expect(!combine_primitives(three_parts(), {0U, 1U}, &out),
         "a slot count that is not one per part is refused");
  expect(!combine_primitives(three_parts(), {0U, 1U, 0U}, nullptr),
         "no destination is refused");
  std::vector<PrimitiveData> mixed = three_parts();
  mixed[1].hasSkin = true;
  expect(!combine_primitives(mixed, {0U, 1U, 0U}, &out),
         "skinned and unskinned parts are refused");
  const std::vector<PrimitiveData> many(engine::core::kMaxMeshSections + 1U,
                                        part(0.0F, false, false, {0U, 1U, 2U}));
  expect(!combine_primitives(many, std::vector<std::uint32_t>(many.size(), 0U),
                             &out),
         "more parts than a mesh holds sections are refused");
  const std::vector<PrimitiveData> full(engine::core::kMaxMeshSections,
                                        part(0.0F, false, false, {}));
  expect(combine_primitives(full, std::vector<std::uint32_t>(full.size(), 0U),
                            &out) &&
             (section_count(out) == engine::core::kMaxMeshSections),
         "as many parts as a mesh holds sections combine");
}

/// EXPECTATION: the layout name lists the streams in interleaved order,
/// as the names written before a mesh had more streams did.
void check_layout_names() {
  using engine::core::kMeshStreamColor;
  using engine::core::kMeshStreamSkin;
  using engine::core::kMeshStreamTexCoord0;
  using engine::core::kMeshStreamTexCoord1;
  expect(interleaved_layout_name(0U) == "position_normal", "bare");
  expect(interleaved_layout_name(kMeshStreamTexCoord0) ==
             "position_normal_texcoord",
         "with UVs");
  expect(interleaved_layout_name(kMeshStreamTexCoord0 | kMeshStreamSkin) ==
             "position_normal_texcoord_joints_weights",
         "skinned");
  expect(interleaved_layout_name(kMeshStreamTexCoord0 | kMeshStreamTexCoord1 |
                                 kMeshStreamColor | kMeshStreamSkin) ==
             "position_normal_texcoord_texcoord1_color_joints_weights",
         "every stream");
}

} // namespace

/// Runs every check; nonzero when one fails.
int main() {
  check_combine();
  check_written_sections();
  check_refusals();
  check_layout_names();
  static_cast<void>(std::remove(kMeshPath));
  if (g_failures != 0) {
    std::fprintf(stderr, "mesh_sections_cook: %d failure(s)\n", g_failures);
    return 1;
  }
  std::puts("mesh_sections_cook: all checks passed");
  return 0;
}

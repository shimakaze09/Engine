// Verifies the mesh cook's optional vertex streams: a primitive's second
// UV set (TEXCOORD_1, chosen by its set index whatever order the source
// lists its attributes in) and its vertex colours (COLOR_0, unsigned bytes
// normalized to [0, 1], or a float RGB given alpha 1) cook into the layout
// core::mesh_vertex_layout gives, and the written file is a v4 mesh of one
// section of every index. A primitive with none of them still cooks to v2.

#include "packer_shared.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include <cgltf.h>

#include "engine/core/mesh_asset.h"

namespace {

constexpr const char *kGltfPath = "mesh_streams_cook_test.gltf";
constexpr const char *kBinPath = "mesh_streams_cook_test.bin";
constexpr const char *kMeshPath = "mesh_streams_cook_test.mesh";

int g_failures = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

bool write_file(const char *path, const void *data, std::size_t size) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const bool ok = std::fwrite(data, 1U, size, file) == size;
  std::fclose(file);
  return ok;
}

/// The sidecar buffer of one triangle: positions, normals, two UV sets,
/// RGBA byte colours, float RGB colours and three indices.
std::vector<std::uint8_t> fixture_bin() {
  const std::array<float, 9U> positions = {0.0F, 0.0F, 0.0F, 1.0F, 0.0F,
                                           0.0F, 0.0F, 1.0F, 0.0F};
  const std::array<float, 9U> normals = {0.0F, 0.0F, 1.0F, 0.0F, 0.0F,
                                         1.0F, 0.0F, 0.0F, 1.0F};
  const std::array<float, 6U> uv0 = {0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F};
  const std::array<float, 6U> uv1 = {0.5F, 0.25F, 0.75F, 0.25F, 0.5F, 0.5F};
  const std::array<std::uint8_t, 12U> bytes = {255U, 0U,  0U, 255U, 0U,   255U,
                                               0U,   51U, 0U, 0U,   255U, 0U};
  const std::array<float, 9U> rgb = {0.25F, 0.5F, 0.75F, 1.0F, 1.0F,
                                     1.0F,  0.0F, 0.0F,  0.0F};
  const std::array<std::uint16_t, 4U> indices = {0U, 1U, 2U, 0U};
  std::vector<std::uint8_t> bin;
  const auto append = [&bin](const void *data, std::size_t size) {
    const auto *begin = static_cast<const std::uint8_t *>(data);
    bin.insert(bin.end(), begin, begin + size);
  };
  append(positions.data(), sizeof(positions)); // 0, 36 bytes
  append(normals.data(), sizeof(normals));     // 36, 36
  append(uv0.data(), sizeof(uv0));             // 72, 24
  append(uv1.data(), sizeof(uv1));             // 96, 24
  append(bytes.data(), sizeof(bytes));         // 120, 12
  append(rgb.data(), sizeof(rgb));             // 132, 36
  append(indices.data(), 6U);                  // 168, 6
  bin.resize(176U, 0U);
  return bin;
}

/// The fixture glTF: one triangle whose attributes are `attributes`, a
/// JSON object body naming the accessors below.
std::string fixture_gltf(const char *attributes) {
  return std::string(
             "{\"asset\":{\"version\":\"2.0\"},"
             "\"buffers\":[{\"uri\":\"mesh_streams_cook_test.bin\","
             "\"byteLength\":176}],"
             "\"bufferViews\":["
             "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
             "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":36},"
             "{\"buffer\":0,\"byteOffset\":72,\"byteLength\":24},"
             "{\"buffer\":0,\"byteOffset\":96,\"byteLength\":24},"
             "{\"buffer\":0,\"byteOffset\":120,\"byteLength\":12},"
             "{\"buffer\":0,\"byteOffset\":132,\"byteLength\":36},"
             "{\"buffer\":0,\"byteOffset\":168,\"byteLength\":6}],"
             "\"accessors\":["
             "{\"bufferView\":0,\"componentType\":5126,\"count\":3,"
             "\"type\":\"VEC3\"},"
             "{\"bufferView\":1,\"componentType\":5126,\"count\":3,"
             "\"type\":\"VEC3\"},"
             "{\"bufferView\":2,\"componentType\":5126,\"count\":3,"
             "\"type\":\"VEC2\"},"
             "{\"bufferView\":3,\"componentType\":5126,\"count\":3,"
             "\"type\":\"VEC2\"},"
             "{\"bufferView\":4,\"componentType\":5121,\"normalized\":true,"
             "\"count\":3,\"type\":\"VEC4\"},"
             "{\"bufferView\":5,\"componentType\":5126,\"count\":3,"
             "\"type\":\"VEC3\"},"
             "{\"bufferView\":6,\"componentType\":5123,\"count\":3,"
             "\"type\":\"SCALAR\"}],"
             "\"meshes\":[{\"primitives\":[{\"indices\":6,\"attributes\":") +
         attributes + "}]}]}";
}

/// Cooks the fixture with `attributes` into `out`; false when the source
/// does not parse or the primitive does not extract.
bool cook_fixture(const char *attributes, PrimitiveData *out) {
  const std::vector<std::uint8_t> bin = fixture_bin();
  const std::string gltf = fixture_gltf(attributes);
  if (!write_file(kBinPath, bin.data(), bin.size()) ||
      !write_file(kGltfPath, gltf.data(), gltf.size())) {
    return false;
  }
  cgltf_options options{};
  cgltf_data *data = nullptr;
  if ((cgltf_parse_file(&options, kGltfPath, &data) != cgltf_result_success) ||
      (cgltf_load_buffers(&options, data, kGltfPath) != cgltf_result_success)) {
    cgltf_free(data);
    return false;
  }
  const bool extracted =
      extract_primitive(&data->meshes[0].primitives[0], out, nullptr);
  cgltf_free(data);
  return extracted;
}

/// EXPECTATION: both UV sets and byte colours cook into the layout's
/// offsets, TEXCOORD_1 by its set index though the source lists it first.
void check_streams_extract() {
  PrimitiveData cooked{};
  expect(cook_fixture("{\"POSITION\":0,\"TEXCOORD_1\":3,\"NORMAL\":1,"
                      "\"COLOR_0\":4,\"TEXCOORD_0\":2}",
                      &cooked),
         "the fixture with every stream extracts");
  const engine::core::MeshVertexLayout layout =
      engine::core::mesh_vertex_layout(primitive_streams(cooked));
  expect(cooked.hasUVs && cooked.hasUV1 && cooked.hasColor && !cooked.hasSkin,
         "both UV sets and the colour are detected");
  expect((primitive_stride_floats(cooked) == 14U) &&
             (cooked.interleavedVertices.size() == 42U),
         "a vertex takes 14 floats: position, normal, two UVs, colour");
  const float *second = cooked.interleavedVertices.data() + 14U;
  expect((second[layout.texCoord0] == 1.0F) &&
             (second[layout.texCoord0 + 1U] == 0.0F),
         "TEXCOORD_0 lands in the first UV slot");
  expect((second[layout.texCoord1] == 0.75F) &&
             (second[layout.texCoord1 + 1U] == 0.25F),
         "TEXCOORD_1 lands in the second, chosen by its set index");
  expect((second[layout.color] == 0.0F) &&
             (second[layout.color + 1U] == 1.0F) &&
             (second[layout.color + 2U] == 0.0F) &&
             (second[layout.color + 3U] == 0.2F),
         "byte colours are normalized to [0, 1]");
  expect(cooked.indices == std::vector<std::uint32_t>{0U, 1U, 2U},
         "the indices cook");
}

/// EXPECTATION: a float RGB colour cooks with alpha 1.
void check_rgb_colour() {
  PrimitiveData cooked{};
  expect(cook_fixture("{\"POSITION\":0,\"NORMAL\":1,\"COLOR_0\":5}", &cooked),
         "the fixture with an RGB colour extracts");
  const engine::core::MeshVertexLayout layout =
      engine::core::mesh_vertex_layout(primitive_streams(cooked));
  expect(!cooked.hasUVs && !cooked.hasUV1 && cooked.hasColor &&
             (primitive_stride_floats(cooked) == 10U),
         "colour alone adds four floats");
  const float *first = cooked.interleavedVertices.data();
  expect((first[layout.color] == 0.25F) && (first[layout.color + 1U] == 0.5F) &&
             (first[layout.color + 2U] == 0.75F) &&
             (first[layout.color + 3U] == 1.0F),
         "an RGB colour gets alpha 1");
}

/// Reads the whole of `path`.
std::vector<std::uint8_t> read_file(const char *path) {
  std::vector<std::uint8_t> bytes;
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  if (file == nullptr) {
    return bytes;
  }
  std::array<std::uint8_t, 256U> chunk{};
  std::size_t read = 0U;
  while ((read = std::fread(chunk.data(), 1U, chunk.size(), file)) > 0U) {
    bytes.insert(bytes.end(), chunk.data(), chunk.data() + read);
  }
  std::fclose(file);
  return bytes;
}

/// EXPECTATION: a primitive with a second UV set or colours writes a v4
/// file of one section; one with neither writes v2, as before.
void check_written_versions() {
  PrimitiveData streams{};
  expect(cook_fixture("{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2,"
                      "\"TEXCOORD_1\":3,\"COLOR_0\":4}",
                      &streams) &&
             write_mesh_file(kMeshPath, streams),
         "the streams fixture writes");
  const std::vector<std::uint8_t> v4 = read_file(kMeshPath);
  engine::core::MeshAssetHeader header{};
  engine::core::MeshAssetStreams block{};
  engine::core::MeshAssetSection section{};
  constexpr std::size_t kTable =
      sizeof(header) + sizeof(block) + sizeof(section);
  expect(v4.size() ==
             kTable + (3U * 14U * sizeof(float)) + (3U * sizeof(std::uint32_t)),
         "the v4 file holds the table, 3 vertices of 14 floats and 3 "
         "indices");
  if (v4.size() >= kTable) {
    std::memcpy(&header, v4.data(), sizeof(header));
    std::memcpy(&block, v4.data() + sizeof(header), sizeof(block));
    std::memcpy(&section, v4.data() + sizeof(header) + sizeof(block),
                sizeof(section));
  }
  expect((header.version == engine::core::kMeshAssetVersion4) &&
             (header.vertexCount == 3U) && (header.indexCount == 3U),
         "the header is v4");
  expect((block.streams == (engine::core::kMeshStreamTexCoord0 |
                            engine::core::kMeshStreamTexCoord1 |
                            engine::core::kMeshStreamColor)) &&
             (block.sectionCount == 1U),
         "the streams block names the three streams and one section");
  expect((section.firstIndex == 0U) && (section.indexCount == 3U) &&
             (section.materialSlot == 0U),
         "the one section is every index, slot 0");

  PrimitiveData plain{};
  expect(
      cook_fixture("{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2}", &plain) &&
          write_mesh_file(kMeshPath, plain),
      "the plain fixture writes");
  const std::vector<std::uint8_t> v2 = read_file(kMeshPath);
  engine::core::MeshAssetHeader plainHeader{};
  if (v2.size() >= sizeof(plainHeader)) {
    std::memcpy(&plainHeader, v2.data(), sizeof(plainHeader));
  }
  expect((plainHeader.version == engine::core::kMeshAssetVersion2) &&
             (v2.size() == sizeof(plainHeader) + (3U * 8U * sizeof(float)) +
                               (3U * sizeof(std::uint32_t))),
         "a mesh v2 holds still cooks to v2");
}

} // namespace

/// Runs this executable or test program.
int main() {
  check_streams_extract();
  check_rgb_colour();
  check_written_versions();
  for (const char *path : {kGltfPath, kBinPath, kMeshPath}) {
    static_cast<void>(std::remove(path));
  }
  if (g_failures != 0) {
    std::fprintf(stderr, "mesh_streams_cook: %d failure(s)\n", g_failures);
    return 1;
  }
  std::puts("mesh_streams_cook: all checks passed");
  return 0;
}

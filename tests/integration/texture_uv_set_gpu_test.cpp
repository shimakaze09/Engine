// Verifies on a real render device that a material texture slot samples
// the UV set its material names (#1483), through both surface paths.
//
// A quad whose two UV sets differ stands three times in a row before the
// camera, textured with a four-texel image, two red on the left and two
// green on the right, so a sample a quarter of the way in reads one
// colour whatever the filtering. Its first set puts every vertex on the
// leftmost texel; its second runs across the image, left edge to right. With the albedo slot on the
// first set (an unlit material, drawn forward) the quad reads red across;
// on the second (unlit, and a lit one drawn into the G-buffer) its left
// quarter reads red and its right quarter green. The quad is written as a
// cooked v4 mesh, and the image and the materials with their sidecars,
// into the asset directory before bootstrap; the scene reaches the quad
// by path.

#include "../gpu_scene_fixture.h"

#include "engine/core/mesh_asset.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kMeshPath = "assets/meshes/texture_uv_set_quad.mesh";
constexpr const char *kImagePath = "assets/textures/texture_uv_set.tga";
constexpr const char *kImageGuid = "7c1e3a5b-9d2f-4b6e-8a0c-2e4f6b8d0a1c";
constexpr const char *kFirstPath = "assets/materials/texture_uv_first.mat";
constexpr const char *kSecondPath = "assets/materials/texture_uv_second.mat";
constexpr const char *kLitPath = "assets/materials/texture_uv_lit.mat";
constexpr const char *kFirstGuid = "1a3c5e7f-2b4d-4f6a-8c0e-3d5f7b9a1c2e";
constexpr const char *kSecondGuid = "2b4d6f8a-3c5e-4a7b-9d1f-4e6a8c0b2d3f";
constexpr const char *kLitGuid = "3c5e7a9b-4d6f-4b8c-ae2a-5f7b9d1c3e4a";

/// The row's depth and its quads' centres and size, in metres.
constexpr float kRowZ = -6.0F;
constexpr float kColumns[3] = {-2.5F, 0.0F, 2.5F};
constexpr float kSize = 1.6F;
/// Where a quad is read: a quarter of its width either side of its centre,
/// where the second set lands between two texels of one colour.
constexpr float kQuarter = kSize * 0.25F;

bool write_bytes(const char *path, const void *bytes, std::size_t size) {
  std::FILE *file = nullptr;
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
  const bool wrote = std::fwrite(bytes, 1U, size, file) == size;
  return (std::fclose(file) == 0) && wrote;
}

bool write_text(const std::string &path, const std::string &text) {
  return write_bytes(path.c_str(), text.data(), text.size());
}

/// A cooked v4 quad of kSize facing +Z with both UV sets: the first holds
/// every vertex on the leftmost texel's centre, the second runs u 0 to 1
/// left to right.
bool write_quad_mesh() {
  engine::core::MeshAssetHeader header{};
  header.magic = engine::core::kMeshAssetMagic;
  header.version = engine::core::kMeshAssetVersion4;
  header.vertexCount = 4U;
  header.indexCount = 6U;
  const engine::core::MeshAssetStreams streams{
      engine::core::kMeshStreamTexCoord0 | engine::core::kMeshStreamTexCoord1,
      1U};
  const engine::core::MeshAssetSection section{0U, 6U, 0U};
  constexpr float h = kSize * 0.5F;
  // clang-format off
  const float vertices[4 * 10] = {
      -h, -h, 0.0F,  0.0F, 0.0F, 1.0F,  0.125F, 0.5F,  0.0F, 1.0F,
       h, -h, 0.0F,  0.0F, 0.0F, 1.0F,  0.125F, 0.5F,  1.0F, 1.0F,
       h,  h, 0.0F,  0.0F, 0.0F, 1.0F,  0.125F, 0.5F,  1.0F, 0.0F,
      -h,  h, 0.0F,  0.0F, 0.0F, 1.0F,  0.125F, 0.5F,  0.0F, 0.0F,
  };
  // clang-format on
  const std::uint32_t indices[6] = {0U, 1U, 2U, 0U, 2U, 3U};
  std::vector<unsigned char> bytes{};
  const auto append = [&bytes](const void *data, std::size_t size) {
    const auto *begin = static_cast<const unsigned char *>(data);
    bytes.insert(bytes.end(), begin, begin + size);
  };
  append(&header, sizeof(header));
  append(&streams, sizeof(streams));
  append(&section, sizeof(section));
  append(vertices, sizeof(vertices));
  append(indices, sizeof(indices));
  return write_bytes(kMeshPath, bytes.data(), bytes.size());
}

/// A 4 x 1 uncompressed true-colour TGA: two red texels, then two green.
bool write_image() {
  // Header: no image id or colour map, type 2, 4 x 1 at 24 bits, origin
  // at the bottom left; then each texel's blue, green and red.
  // clang-format off
  const unsigned char tga[18 + 12] = {
      0U, 0U, 2U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 4U, 0U, 1U, 0U, 24U, 0U,
      0U, 0U, 255U,  0U, 0U, 255U,  0U, 255U, 0U,  0U, 255U, 0U};
  // clang-format on
  return write_bytes(kImagePath, tga, sizeof(tga));
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

/// A material with a white albedo whose albedo slot is the image, on the
/// second UV set when `second`.
std::string material(const char *shading, bool second) {
  const std::string slot =
      second ? std::string("{\"texture\":\"") + kImageGuid + "\",\"uvSet\":1}"
             : std::string("\"") + kImageGuid + "\"";
  return std::string("{\"version\":4,\"shadingModel\":\"") + shading +
         "\",\"albedo\":[1,1,1],\"roughness\":1,\"metallic\":0,"
         "\"textures\":{\"albedo\":" +
         slot + "}}";
}

bool write_project_files() {
  std::error_code ec{};
  for (const char *folder :
       {"assets/meshes", "assets/materials", "assets/textures"}) {
    std::filesystem::create_directories(folder, ec);
  }
  return !ec && write_quad_mesh() && write_image() &&
         write_text(std::string(kImagePath) + ".meta", meta(kImageGuid)) &&
         write_text(std::string(kFirstPath) + ".meta", meta(kFirstGuid)) &&
         write_text(std::string(kSecondPath) + ".meta", meta(kSecondGuid)) &&
         write_text(std::string(kLitPath) + ".meta", meta(kLitGuid)) &&
         write_text(kFirstPath, material("unlit", false)) &&
         write_text(kSecondPath, material("unlit", true)) &&
         write_text(kLitPath, material("pbr", true));
}

void remove_project_files() {
  std::error_code ec{};
  for (const char *path :
       {kMeshPath, kImagePath, kFirstPath, kSecondPath, kLitPath}) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

/// Adds the quad at column `column` with `materialPath`.
bool add_quad(World &world, int column, const char *materialPath) {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(kColumns[column], 0.0F, kRowZ);
  const Entity entity = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path(kMeshPath);
  mesh.materialAssetId = engine::content::make_asset_id_from_path(materialPath);
  return (entity != kInvalidEntity) && world.add_mesh_component(entity, mesh);
}

/// The mean red, green and blue over the 9 x 9 block centred on where
/// the point `x` metres along the row projects, through the 60-degree
/// vertical field of view look_from gives.
std::array<double, 3> colour_at(const CapturedFrame &frame, float x) noexcept {
  const double aspect =
      static_cast<double>(frame.width) / static_cast<double>(frame.height);
  const double halfWidth =
      static_cast<double>(-kRowZ) * std::tan(0.5235987756) * aspect;
  const int cx =
      static_cast<int>((0.5 + (static_cast<double>(x) / (2.0 * halfWidth))) *
                       static_cast<double>(frame.width));
  const int cy = static_cast<int>(frame.height / 2U);
  constexpr int r = 4;
  std::array<double, 3> sum{};
  for (int y = cy - r; y <= cy + r; ++y) {
    for (int px = cx - r; px <= cx + r; ++px) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sum[c] += frame.channel(static_cast<std::uint32_t>(px),
                                static_cast<std::uint32_t>(y), c);
      }
    }
  }
  // The frame's channels run blue, green, red.
  const double count = static_cast<double>((2 * r + 1) * (2 * r + 1));
  return {sum[2] / count, sum[1] / count, sum[0] / count};
}

/// Whether channel `channel` of `rgb` is at least `minimum` and both
/// others are under a fifth of it.
bool is_pure(const std::array<double, 3> &rgb, std::size_t channel,
             double minimum) noexcept {
  for (std::size_t c = 0U; c < 3U; ++c) {
    if ((c == channel) ? (rgb[c] < minimum) : (rgb[c] >= 0.2 * rgb[channel])) {
      return false;
    }
  }
  return true;
}

/// Reads column `column`'s two quarters, printing them as `name`; whether
/// the left is red and the right is `rightChannel`, each at least
/// `minimum`.
bool quarters_are(const CapturedFrame &frame, int column, const char *name,
                  std::size_t rightChannel, double minimum) {
  const std::array<double, 3> left =
      colour_at(frame, kColumns[column] - kQuarter);
  const std::array<double, 3> right =
      colour_at(frame, kColumns[column] + kQuarter);
  std::printf("%s: left %.1f %.1f %.1f, right %.1f %.1f %.1f\n", name, left[0],
              left[1], left[2], right[0], right[1], right[2]);
  return is_pure(left, 0U, minimum) && is_pure(right, rightChannel, minimum);
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");

  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent sunLight{};
  sunLight.direction = engine::math::Vec3(0.1F, -0.2F, -1.0F);
  sunLight.intensity = 3.0F;
  if (!add_quad(world, 0, kFirstPath) || !add_quad(world, 1, kSecondPath) ||
      !add_quad(world, 2, kLitPath) || (sun == kInvalidEntity) ||
      !world.add_light_component(sun, sunLight) ||
      !engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 0.0F),
                                engine::math::Vec3(0.0F, 0.0F, -1.0F))) {
    return 10;
  }
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 30) ||
      !engine::tests::capture_presented_frame(pipeline, "texture_uv_set.tga",
                                              &frame)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  int result = 0;
  if (!quarters_are(frame, 0, "first set, unlit", 0U, 128.0)) {
    std::fprintf(stderr, "FAIL: the slot on the first set does not read the "
                         "red texel across the quad\n");
    result = 11;
  }
  if (!quarters_are(frame, 1, "second set, unlit", 1U, 128.0)) {
    std::fprintf(stderr, "FAIL: the forward-drawn slot on the second set "
                         "does not run across the image\n");
    result = 12;
  }
  if (!quarters_are(frame, 2, "second set, lit", 1U, 24.0)) {
    std::fprintf(stderr, "FAIL: the G-buffer slot on the second set does "
                         "not run across the image\n");
    result = 13;
  }
  return result;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test assets\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("texture_uv_set_gpu_test", &run);
  remove_project_files();
  return result;
}

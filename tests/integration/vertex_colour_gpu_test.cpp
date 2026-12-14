// Verifies on a real render device that a mesh's vertex colours multiply
// its material's base colour, through both surface paths, and that a mesh
// without them draws as before.
//
// Four objects stand in a row in front of the camera under a sun behind
// it: a quad whose vertices are all coloured red, once with a white unlit
// material (drawn forward) and once with a white physically-based one
// (drawn into the G-buffer), then a built-in cube, which has no colours,
// with each of the same two materials. The red quads read red; the cubes
// read grey or white, not tinted by whatever the backend reads for a
// colour stream the mesh does not have. The quad is written as a cooked
// v4 mesh, and the materials with their sidecars, into the asset
// directory before bootstrap; the scene reaches the quad by path.

#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"
#include "engine/core/mesh_asset.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kMeshPath = "assets/meshes/vertex_colour_quad.mesh";
constexpr const char *kUnlitPath = "assets/materials/vertex_colour_unlit.mat";
constexpr const char *kLitPath = "assets/materials/vertex_colour_lit.mat";
constexpr const char *kUnlitGuid = "4e9a3162-8cb5-4fa7-92a4-713aeb05c896";
constexpr const char *kLitGuid = "5fab4273-9dc6-40b8-a3b5-824bfc16d9a7";

/// The row's depth and its objects' centres and size, in metres.
constexpr float kRowZ = -6.0F;
constexpr float kColumns[4] = {-3.0F, -1.0F, 1.0F, 3.0F};
constexpr float kSize = 1.6F;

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

/// A cooked v4 quad of kSize facing +Z whose four vertices carry
/// position, normal and the colour red: one section of six indices.
bool write_quad_mesh() {
  engine::core::MeshAssetHeader header{};
  header.magic = engine::core::kMeshAssetMagic;
  header.version = engine::core::kMeshAssetVersion4;
  header.vertexCount = 4U;
  header.indexCount = 6U;
  const engine::core::MeshAssetStreams streams{engine::core::kMeshStreamColor,
                                               1U};
  const engine::core::MeshAssetSection section{0U, 6U, 0U};
  constexpr float h = kSize * 0.5F;
  // clang-format off
  const float vertices[4 * 10] = {
      -h, -h, 0.0F,  0.0F, 0.0F, 1.0F,  1.0F, 0.0F, 0.0F, 1.0F,
       h, -h, 0.0F,  0.0F, 0.0F, 1.0F,  1.0F, 0.0F, 0.0F, 1.0F,
       h,  h, 0.0F,  0.0F, 0.0F, 1.0F,  1.0F, 0.0F, 0.0F, 1.0F,
      -h,  h, 0.0F,  0.0F, 0.0F, 1.0F,  1.0F, 0.0F, 0.0F, 1.0F,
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

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/meshes", ec);
  std::filesystem::create_directories("assets/materials", ec);
  return !ec && write_quad_mesh() &&
         write_text(std::string(kUnlitPath) + ".meta", meta(kUnlitGuid)) &&
         write_text(std::string(kLitPath) + ".meta", meta(kLitGuid)) &&
         write_text(kUnlitPath, "{\"version\":4,\"shadingModel\":\"unlit\","
                                "\"albedo\":[1,1,1]}") &&
         write_text(kLitPath, "{\"version\":4,\"albedo\":[1,1,1],"
                              "\"roughness\":1,\"metallic\":0}");
}

void remove_project_files() {
  std::error_code ec{};
  for (const char *path : {kMeshPath, kUnlitPath, kLitPath}) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

/// Adds an object at column `column` drawing `meshPath` with
/// `materialPath`, scaled so a built-in unit cube is kSize across.
bool add_object(World &world, int column, const char *meshPath, float scale,
                const char *materialPath) {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(kColumns[column], 0.0F, kRowZ);
  transform.scale = engine::math::Vec3(scale, scale, scale);
  const Entity entity = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path(meshPath);
  mesh.materialAssetId = engine::content::make_asset_id_from_path(materialPath);
  return (entity != kInvalidEntity) && world.add_mesh_component(entity, mesh);
}

/// The mean red, green and blue over the (2r+1)^2 block centred on
/// where column `column`'s centre projects, through the 60-degree vertical
/// field of view look_from gives.
std::array<double, 3> column_colour(const CapturedFrame &frame, int column,
                                    int r) noexcept {
  const double aspect =
      static_cast<double>(frame.width) / static_cast<double>(frame.height);
  const double halfWidth =
      static_cast<double>(-kRowZ) * std::tan(0.5235987756) * aspect;
  const int cx = static_cast<int>(
      (0.5 + (static_cast<double>(kColumns[column]) / (2.0 * halfWidth))) *
      static_cast<double>(frame.width));
  const int cy = static_cast<int>(frame.height / 2U);
  std::array<double, 3> sum{};
  for (int y = cy - r; y <= cy + r; ++y) {
    for (int x = cx - r; x <= cx + r; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sum[c] += frame.channel(static_cast<std::uint32_t>(x),
                                static_cast<std::uint32_t>(y), c);
      }
    }
  }
  // The frame's channels run blue, green, red.
  const double count = static_cast<double>((2 * r + 1) * (2 * r + 1));
  return {sum[2] / count, sum[1] / count, sum[0] / count};
}

/// Whether `rgb` is red: bright in red, and green and blue each under a
/// fifth of it.
bool is_red(const std::array<double, 3> &rgb, double minimum) noexcept {
  return (rgb[0] >= minimum) && (rgb[1] < 0.2 * rgb[0]) &&
         (rgb[2] < 0.2 * rgb[0]);
}

/// Whether `rgb` is grey: bright enough, and no channel more than a tenth
/// of the brightest (plus a few levels of rounding) from another.
bool is_grey(const std::array<double, 3> &rgb, double minimum) noexcept {
  const double hi = std::fmax(rgb[0], std::fmax(rgb[1], rgb[2]));
  const double lo = std::fmin(rgb[0], std::fmin(rgb[1], rgb[2]));
  return (lo >= minimum) && ((hi - lo) <= (0.1 * hi) + 4.0);
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::capture_presented_frame;
  using engine::tests::checked;
  using engine::tests::settle_frames;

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
  if (!add_object(world, 0, kMeshPath, 1.0F, kUnlitPath) ||
      !add_object(world, 1, kMeshPath, 1.0F, kLitPath) ||
      !add_object(world, 2, "builtin://cube", kSize, kUnlitPath) ||
      !add_object(world, 3, "builtin://cube", kSize, kLitPath) ||
      (sun == kInvalidEntity) || !world.add_light_component(sun, sunLight) ||
      !engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 0.0F),
                                engine::math::Vec3(0.0F, 0.0F, -1.0F))) {
    return 10;
  }

  CapturedFrame frame{};
  if (!settle_frames(pipeline, 30) ||
      !capture_presented_frame(pipeline, "vertex_colour.tga", &frame)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  const char *const names[4] = {"unlit coloured quad", "lit coloured quad",
                                "unlit cube", "lit cube"};
  std::array<double, 3> colours[4] = {};
  for (int column = 0; column < 4; ++column) {
    colours[column] = column_colour(frame, column, 4);
    std::printf("%s: %.1f %.1f %.1f\n", names[column], colours[column][0],
                colours[column][1], colours[column][2]);
  }
  int result = 0;
  if (!is_red(colours[0], 128.0)) {
    std::fprintf(stderr, "FAIL: the forward-drawn quad is not red\n");
    result = 11;
  }
  if (!is_red(colours[1], 24.0)) {
    std::fprintf(stderr, "FAIL: the G-buffer-drawn quad is not red\n");
    result = 12;
  }
  if (!is_grey(colours[2], 128.0)) {
    std::fprintf(stderr, "FAIL: the forward-drawn cube is tinted\n");
    result = 13;
  }
  if (!is_grey(colours[3], 24.0)) {
    std::fprintf(stderr, "FAIL: the G-buffer-drawn cube is tinted\n");
    result = 14;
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
      engine::tests::run_gpu_scene_test("vertex_colour_gpu_test", &run);
  remove_project_files();
  return result;
}

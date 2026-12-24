// Verifies on a real render device that an image on a built-in shape shows
// where the shape puts it (#1666). Five shapes turn their front to the
// camera, in an unlit material whose image is red and green over blue and
// white: around the middle of every front the four colours show in that
// order, so the image is there, upright and not mirrored. Beside them a
// cooked mesh without texture coordinates wears the same material and shows
// one colour all over, where the device used to lay the image out by the
// vertex positions.
//
// The material, its image, the mesh and their sidecars are written into the
// asset directory before bootstrap, so the production importer and catalog
// find them, and are removed again.

#include "../gpu_scene_fixture.h"
#include "../png_fixture.h"

#include "engine/core/mesh_asset.h"
#include "engine/math/quat.h"
#include "engine/math/vec3.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <system_error>
#include <vector>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kImagePath = "assets/textures/shape_textures.png";
constexpr const char *kImageGuid = "b1d5a0c4-7e32-4f69-9a18-3c6f0d2e8b57";
constexpr const char *kMaterialPath = "assets/materials/shape_textures.mat";
constexpr const char *kMaterialGuid = "c2e6b1d5-8f43-4a7a-8b29-4d701e3f9c68";
constexpr const char *kBarePath = "assets/meshes/shape_textures_bare.mesh";

/// How far before the camera every front is, in metres.
constexpr float kFront = 4.5F;
/// How far from the middle of a front its four colours are read, across and
/// up, in metres.
constexpr float kAside = 0.15F;

/// A mesh whose front, `depth` before its own centre, has its middle at
/// (`x`, `y`) of the camera's view.
struct Item final {
  const char *mesh;
  float x;
  float y;
  float depth;
  /// Ten metres of ground: made one metre, and stood up so that its top
  /// looks at the camera and its -Z edge is uppermost.
  bool ground = false;
};
constexpr std::array<Item, 5U> kShapes = {{
    {"builtin://cube", -1.6F, 1.0F, 0.5F},
    {"builtin://sphere", 0.0F, 1.0F, 0.5F},
    {"builtin://capsule", 1.6F, 1.0F, 0.5F},
    {"builtin://cylinder", -1.6F, -1.0F, 0.5F},
    {"builtin://plane", 0.0F, -1.0F, 0.0F, true},
}};
constexpr Item kBare{kBarePath, 1.6F, -1.0F, 0.0F};

bool write_file(const std::string &path, const std::string &bytes) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  file.close();
  return !file.fail();
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

/// Red and green over blue and white, 32 texels each way.
std::string image() {
  constexpr std::uint32_t kSize = 64U;
  std::vector<unsigned char> rgb;
  rgb.reserve(std::size_t{3U} * kSize * kSize);
  for (std::uint32_t y = 0U; y < kSize; ++y) {
    for (std::uint32_t x = 0U; x < kSize; ++x) {
      const bool right = x >= (kSize / 2U);
      const bool low = y >= (kSize / 2U);
      for (const bool lit : {right == low, right, low}) {
        rgb.push_back(lit ? 255U : 0U);
      }
    }
  }
  const std::vector<unsigned char> png =
      engine::tests::encode_rgb8_png(kSize, kSize, rgb);
  return std::string(png.begin(), png.end());
}

/// A cooked (v1: position and normal) square, a metre across and facing +Z.
std::string bare_square() {
  engine::core::MeshAssetHeader header{};
  header.version = engine::core::kMeshAssetVersion;
  header.vertexCount = 4U;
  header.indexCount = 6U;
  const float vertices[4 * 6] = {-0.5F, -0.5F, 0.0F, 0.0F, 0.0F, 1.0F,
                                 0.5F,  -0.5F, 0.0F, 0.0F, 0.0F, 1.0F,
                                 0.5F,  0.5F,  0.0F, 0.0F, 0.0F, 1.0F,
                                 -0.5F, 0.5F,  0.0F, 0.0F, 0.0F, 1.0F};
  const std::uint32_t indices[6] = {0U, 1U, 2U, 0U, 2U, 3U};
  std::string bytes;
  bytes.append(reinterpret_cast<const char *>(&header), sizeof(header));
  bytes.append(reinterpret_cast<const char *>(vertices), sizeof(vertices));
  bytes.append(reinterpret_cast<const char *>(indices), sizeof(indices));
  return bytes;
}

bool write_project_files() {
  std::error_code ec{};
  for (const char *folder :
       {"assets/textures", "assets/materials", "assets/meshes"}) {
    std::filesystem::create_directories(folder, ec);
  }
  return !ec && write_file(kImagePath, image()) &&
         write_file(std::string(kImagePath) + ".meta", meta(kImageGuid)) &&
         write_file(std::string(kMaterialPath) + ".meta",
                    meta(kMaterialGuid)) &&
         write_file(kMaterialPath,
                    std::string("{\"version\":4,\"shadingModel\":\"unlit\","
                                "\"albedo\":[1,1,1],"
                                "\"textures\":{\"albedo\":\"") +
                        kImageGuid + "\"}}") &&
         write_file(kBarePath, bare_square());
}

void remove_project_files() {
  std::error_code ec{};
  for (const char *path : {kImagePath, kMaterialPath, kBarePath}) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

bool add_item(World &world, const Item &item) {
  engine::runtime::Transform transform{};
  transform.position = Vec3(item.x, item.y, -kFront - item.depth);
  if (item.ground) {
    transform.scale = Vec3(0.1F, 1.0F, 0.1F);
    transform.rotation =
        engine::math::from_axis_angle(Vec3(1.0F, 0.0F, 0.0F), 1.5707963268F);
  }
  const Entity entity = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path(item.mesh);
  mesh.materialAssetId =
      engine::content::make_asset_id_from_path(kMaterialPath);
  return (entity != kInvalidEntity) && world.add_mesh_component(entity, mesh);
}

/// The colour of a spot of the frame, blue, green and red.
using Colour = std::array<double, 3U>;

/// The mean colour around the point `x`, `y` of the plane the fronts are in,
/// as the camera's 60 degrees show it.
Colour colour_at(const CapturedFrame &frame, float x, float y) noexcept {
  constexpr int kRadius = 3;
  const float perMetre = static_cast<float>(frame.height) /
                         (2.0F * kFront * std::tan(1.0471975512F * 0.5F));
  const int cx = static_cast<int>((static_cast<float>(frame.width) * 0.5F) +
                                  (x * perMetre));
  const int cy = static_cast<int>((static_cast<float>(frame.height) * 0.5F) -
                                  (y * perMetre));
  Colour sum{};
  for (int row = cy - kRadius; row <= cy + kRadius; ++row) {
    for (int column = cx - kRadius; column <= cx + kRadius; ++column) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sum[c] += frame.channel(static_cast<std::uint32_t>(column),
                                static_cast<std::uint32_t>(row), c);
      }
    }
  }
  constexpr double kPixels = (2.0 * kRadius + 1.0) * (2.0 * kRadius + 1.0);
  for (double &channel : sum) {
    channel /= kPixels;
  }
  return sum;
}

/// What to call `colour`: a channel is lit from half the brightest one's
/// level, whatever the display transform makes of a full one.
const char *name_of(const Colour &colour) noexcept {
  constexpr std::array<const char *, 8U> kNames = {
      "black", "red", "green", "yellow", "blue", "magenta", "cyan", "white"};
  const double brightest = std::max({colour[0], colour[1], colour[2]});
  const auto lit = [&](std::size_t channel, std::size_t bit) {
    return ((brightest > 40.0) && (colour[channel] > (brightest * 0.5))) ? bit
                                                                         : 0U;
  };
  return kNames[lit(2U, 1U) | lit(1U, 2U) | lit(0U, 4U)];
}

/// The four colours around the middle of `item`'s front: the upper two, then
/// the lower two.
std::array<Colour, 4U> front_of(const CapturedFrame &frame,
                                const Item &item) noexcept {
  return {colour_at(frame, item.x - kAside, item.y + kAside),
          colour_at(frame, item.x + kAside, item.y + kAside),
          colour_at(frame, item.x - kAside, item.y - kAside),
          colour_at(frame, item.x + kAside, item.y - kAside)};
}

/// Whether the front shows the image's four quarters where they belong.
bool shows_image(const CapturedFrame &frame, const Item &item) {
  const std::array<Colour, 4U> front = front_of(frame, item);
  std::string seen;
  for (const Colour &colour : front) {
    seen += std::string(seen.empty() ? "" : ", ") + name_of(colour);
  }
  std::printf("%s: %s\n", item.mesh, seen.c_str());
  return seen == "red, green, blue, white";
}

/// Whether the front of the mesh without coordinates is lit and of one
/// colour, to the two levels an 8-bit readback of one value rounds by.
bool shows_one_colour(const CapturedFrame &frame) {
  const std::array<Colour, 4U> front = front_of(frame, kBare);
  double most = 0.0;
  double apart = 0.0;
  for (const Colour &colour : front) {
    for (std::size_t c = 0U; c < colour.size(); ++c) {
      most = std::max(most, colour[c]);
      apart = std::max(apart, std::fabs(colour[c] - front[0][c]));
    }
  }
  std::printf("%s: %.1f at most, %.1f apart\n", kBare.mesh, most, apart);
  return (most > 40.0) && (apart <= 2.0);
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  if (!std::all_of(kShapes.begin(), kShapes.end(),
                   [&](const Item &item) { return add_item(world, item); }) ||
      !add_item(world, kBare) ||
      !engine::tests::look_from(world, Vec3(0.0F, 0.0F, 0.0F),
                                Vec3(0.0F, 0.0F, -1.0F))) {
    return 10;
  }
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 30) ||
      !engine::tests::capture_presented_frame(pipeline, "shape_textures.tga",
                                              &frame)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  int result = 0;
  for (const Item &item : kShapes) {
    if (!shows_image(frame, item)) {
      std::fprintf(stderr,
                   "FAIL: %s does not show red and green over blue and "
                   "white\n",
                   item.mesh);
      result = 11;
    }
  }
  if (!shows_one_colour(frame)) {
    std::fprintf(stderr, "FAIL: a mesh without texture coordinates does not "
                         "show one colour\n");
    result = 12;
  }
  return result;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test's files\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("shape_textures_gpu_test", &run);
  remove_project_files();
  return result;
}

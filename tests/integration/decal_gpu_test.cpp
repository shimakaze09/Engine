// Verifies on a real render device that a Decal covers the G-buffer albedo
// of the surfaces inside its box and on its render layers, leaves their
// metallic, draws in its sort order, and is not drawn on the forward path
// (#188).
//
// Two white, non-metallic floor tiles meet under the view's axis, the
// left one on render layer 0 and the right one on layer 1. A red decal
// box covering both covers layer 0 alone. Read through the G-buffer's
// albedo view (r_gbuffer_debug 1) the left point is red and the right
// one white; through its metallic view (3) both stay black, which a blend
// that wrote the decal's opacity into the albedo's alpha would turn
// white. A blue decal over the red one with a higher sort order turns the
// left point blue, and raising the red one's order above it turns it red
// again; the frame's stats count one decal draw, then two. With the blue
// one gone and the red box moved left until the left point lies outside
// it, the left point is white again: a decal stops at its box. The lit
// forward frame shows no decal: both points read alike.

#include "../cvar_int.h"
#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

/// A material file and the GUID its sidecar gives it.
struct MaterialFile final {
  const char *path;
  const char *guid;
  const char *body;
};

constexpr MaterialFile kFloor{
    "assets/materials/decal_floor.mat", "1f2e3d4c-5b6a-4978-8695-a4b3c2d1e0f9",
    "{\"version\":4,\"shadingModel\":\"pbr\",\"albedo\":[1,1,1],"
    "\"metallic\":0,\"roughness\":1}"};
constexpr MaterialFile kRed{
    "assets/materials/decal_red.mat", "2a3b4c5d-6e7f-4081-9293-a4b5c6d7e8f9",
    "{\"version\":4,\"shadingModel\":\"pbr\",\"albedo\":[1,0,0],"
    "\"metallic\":0,\"roughness\":1,\"opacity\":1}"};
constexpr MaterialFile kBlue{
    "assets/materials/decal_blue.mat", "3b4c5d6e-7f80-4192-a3b4-c5d6e7f8091a",
    "{\"version\":4,\"shadingModel\":\"pbr\",\"albedo\":[0,0,1],"
    "\"metallic\":0,\"roughness\":1,\"opacity\":1}"};
constexpr const MaterialFile *kMaterials[] = {&kFloor, &kRed, &kBlue};

/// A channel the decal set is above this level, and one it cleared below
/// kDark: the tonemap maps a G-buffer value of 1 to well over a quarter of
/// the display range and 0 to 0, and the 8-bit albedo rounds by one code.
constexpr double kBright = 64.0;
constexpr double kDark = 16.0;
/// The sampled floor points sit this far either side of the view's axis.
constexpr float kSampleOffset = 0.7F;
/// The camera, above and in front of the floor's origin, looking at it.
constexpr float kCameraHeight = 6.0F;
constexpr float kCameraBack = 3.0F;

bool write_text(const std::string &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  bool ok = !ec;
  for (const MaterialFile *material : kMaterials) {
    ok = ok &&
         write_text(std::string(material->path) + ".meta",
                    std::string("{\"schemaVersion\": 1, \"guid\": \"") +
                        material->guid + "\"}\n") &&
         write_text(material->path, material->body);
  }
  return ok;
}

void remove_project_files() {
  std::error_code ec{};
  for (const MaterialFile *material : kMaterials) {
    std::filesystem::remove(material->path, ec);
    std::filesystem::remove(std::string(material->path) + ".meta", ec);
  }
}

/// The mean of each channel over a square of side 2r + 1, red first.
struct Rgb final {
  double r = -1.0;
  double g = -1.0;
  double b = -1.0;
};

Rgb block_rgb(const CapturedFrame &frame, int cx, int cy, int r) noexcept {
  double sums[3] = {};
  int count = 0;
  for (int y = cy - r; y <= cy + r; ++y) {
    for (int x = cx - r; x <= cx + r; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sums[c] += frame.channel(static_cast<std::uint32_t>(x),
                                 static_cast<std::uint32_t>(y), c);
      }
      ++count;
    }
  }
  // CapturedFrame channels are blue, green, red.
  const double n = static_cast<double>(count);
  return {sums[2] / n, sums[1] / n, sums[0] / n};
}

/// The two sampled floor points' colours.
struct Points final {
  Rgb left{};
  Rgb right{};
};

/// The sampled points in the next settled frame; negative levels when the
/// device returned no readback. The camera looks at the floor's origin, so
/// the floor's x axis projects onto the centre row, each point as far from
/// the centre as its offset over the view distance under the 60 degree
/// vertical field of view.
Points read_points(engine::EnginePipeline &pipeline, const char *name) {
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 20) ||
      !engine::tests::capture_presented_frame(pipeline, name, &frame)) {
    return {};
  }
  const double aspect =
      static_cast<double>(frame.width) / static_cast<double>(frame.height);
  const double distance =
      std::sqrt((kCameraHeight * kCameraHeight) + (kCameraBack * kCameraBack));
  const double halfWidth = distance * std::tan(0.5235987755982988) * aspect;
  const double offset = 0.5 * (kSampleOffset / halfWidth) * frame.width;
  const int cy = static_cast<int>(frame.height / 2U);
  const double cx = 0.5 * frame.width;
  const Points points{block_rgb(frame, static_cast<int>(cx - offset), cy, 3),
                      block_rgb(frame, static_cast<int>(cx + offset), cy, 3)};
  std::printf("%s: left (%.1f, %.1f, %.1f) right (%.1f, %.1f, %.1f)\n", name,
              points.left.r, points.left.g, points.left.b, points.right.r,
              points.right.g, points.right.b);
  return points;
}

engine::content::AssetId material_id(const MaterialFile &material) {
  return engine::content::make_asset_id_from_path(material.path);
}

/// A white floor tile of `scale` centred at `position` on `layers`.
bool add_tile(World &world, const engine::math::Vec3 &position,
              std::uint32_t layers) {
  engine::runtime::Transform transform{};
  transform.position = position;
  transform.scale = engine::math::Vec3(2.0F, 0.1F, 4.0F);
  const Entity tile = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId = material_id(kFloor);
  mesh.layers = layers;
  return (tile != kInvalidEntity) && world.add_mesh_component(tile, mesh);
}

/// A decal of `material` centred on the floor's origin, covering both
/// tiles' tops, on render layer 0 alone.
Entity add_decal(World &world, const MaterialFile &material,
                 std::int32_t sortOrder) {
  const Entity entity = world.create_scene_object();
  engine::runtime::DecalComponent decal{};
  decal.materialAssetId = material_id(material);
  decal.size = engine::math::Vec3(4.0F, 1.0F, 4.0F);
  decal.layers = 0x1U;
  decal.sortOrder = sortOrder;
  return ((entity != kInvalidEntity) && world.add_decal(entity, decal))
             ? entity
             : kInvalidEntity;
}

bool is_white(const Rgb &c) noexcept {
  return (c.r > kBright) && (c.g > kBright) && (c.b > kBright) &&
         (std::fabs(c.r - c.g) <= kDark) && (std::fabs(c.g - c.b) <= kDark);
}
bool is_red(const Rgb &c) noexcept {
  return (c.r > kBright) && (c.g < kDark) && (c.b < kDark);
}
bool is_blue(const Rgb &c) noexcept {
  return (c.b > kBright) && (c.r < kDark) && (c.g < kDark);
}
bool is_black(const Rgb &c) noexcept {
  return (c.r < kDark) && (c.g < kDark) && (c.b < kDark);
}

/// The albedo view's left point must pass `left` and its right one stay
/// white; `code` on failure.
int check_albedo(engine::EnginePipeline &pipeline, const char *name,
                 bool (*left)(const Rgb &) noexcept, int code) {
  const Points points = read_points(pipeline, name);
  if (!left(points.left) || !is_white(points.right)) {
    std::fprintf(stderr, "FAIL: %s shows the wrong decal\n", name);
    return code;
  }
  return 0;
}

void set_quiet_post() {
  using engine::tests::checked;
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");
}

/// Builds the floor, the light, the camera and the red decal.
Entity build_scene(World &world) {
  using engine::math::Vec3;
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = Vec3(0.0F, -1.0F, 0.0F);
  light.intensity = 2.0F;
  if (!add_tile(world, Vec3(-1.0F, -0.05F, 0.0F), 0x1U) ||
      !add_tile(world, Vec3(1.0F, -0.05F, 0.0F), 0x2U) ||
      (sun == kInvalidEntity) || !world.add_light_component(sun, light) ||
      !engine::tests::look_from(world, Vec3(0.0F, kCameraHeight, kCameraBack),
                                Vec3(0.0F, 0.0F, 0.0F))) {
    return kInvalidEntity;
  }
  return add_decal(world, kRed, 0);
}

/// The decal draws the last frame's stats count.
std::uint32_t decal_draws() noexcept {
  return engine::renderer::renderer_get_last_frame_stats().decalDraws;
}

/// With the blue decal gone and the red one's box moved to x in [-5, -1],
/// the left point, at x = -0.7, is outside every box and white again.
int check_clipped(engine::EnginePipeline &pipeline, World &world, Entity red,
                  Entity blue) {
  engine::runtime::Transform moved{};
  moved.position = engine::math::Vec3(-3.0F, 0.0F, 0.0F);
  if (!world.remove_decal(blue) || !world.add_transform(red, moved)) {
    return 13;
  }
  return check_albedo(pipeline, "decal_clipped.tga", &is_white, 55);
}

/// The forward frame draws no decal: both points are lit alike.
int check_forward(engine::EnginePipeline &pipeline) {
  using engine::tests::checked;
  checked(engine::tests::set_cvar_int("r_gbuffer_debug", 0), "r_gbuffer_debug");
  checked(engine::core::cvar_set_bool("r_deferred", false), "r_deferred");
  const Points forward = read_points(pipeline, "decal_forward.tga");
  if ((std::fabs(forward.left.r - forward.right.r) > 4.0) ||
      (std::fabs(forward.left.g - forward.right.g) > 4.0) ||
      (std::fabs(forward.left.b - forward.right.b) > 4.0)) {
    std::fprintf(stderr, "FAIL: the forward path drew a decal\n");
    return 60;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  set_quiet_post();
  const Entity red = build_scene(world);
  if (red == kInvalidEntity) {
    return 10;
  }
  checked(engine::core::cvar_set_bool("r_deferred", true), "r_deferred");
  checked(engine::tests::set_cvar_int("r_gbuffer_debug", 1), "r_gbuffer_debug");
  const Points first = read_points(pipeline, "decal_red.tga");
  if (first.left.r < 0.0) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  if (!is_red(first.left) || !is_white(first.right) || (decal_draws() != 1U)) {
    std::fprintf(stderr, "FAIL: the red decal covers the wrong surfaces\n");
    return 20;
  }
  checked(engine::tests::set_cvar_int("r_gbuffer_debug", 3), "r_gbuffer_debug");
  const Points metallic = read_points(pipeline, "decal_metallic.tga");
  if (!is_black(metallic.left) || !is_black(metallic.right)) {
    std::fprintf(stderr, "FAIL: the decal changed the surface's metallic\n");
    return 30;
  }
  checked(engine::tests::set_cvar_int("r_gbuffer_debug", 1), "r_gbuffer_debug");
  const Entity blue = add_decal(world, kBlue, 1);
  if (blue == kInvalidEntity) {
    return 11;
  }
  if (const int result =
          check_albedo(pipeline, "decal_blue_over.tga", &is_blue, 40);
      result != 0) {
    return result;
  }
  if (decal_draws() != 2U) {
    std::fprintf(stderr, "FAIL: the stats count %u decal draws, not 2\n",
                 decal_draws());
    return 41;
  }
  engine::runtime::DecalComponent *decal = world.get_decal_ptr(red);
  if (decal == nullptr) {
    return 12;
  }
  decal->sortOrder = 2;
  if (const int result =
          check_albedo(pipeline, "decal_red_over.tga", &is_red, 50);
      result != 0) {
    return result;
  }
  if (const int result = check_clipped(pipeline, world, red, blue);
      result != 0) {
    return result;
  }
  return check_forward(pipeline);
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test materials\n");
    remove_project_files();
    return 1;
  }
  const int result = engine::tests::run_gpu_scene_test("decal_gpu_test", &run);
  remove_project_files();
  return result;
}

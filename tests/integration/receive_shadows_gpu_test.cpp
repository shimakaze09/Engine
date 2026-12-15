// Verifies on a real render device that a mesh's Receive Shadows decides
// whether shadow maps darken it, on the deferred and on the forward path
// alike (#1492).
//
// Two thin white floor tiles meet under the view's axis, the left one
// receiving shadows and the right one not. A slab hangs behind them and a
// sun slanting forward throws its shadow across both. The left tile goes
// dark where the shadow falls and the right one stays lit; with both
// receiving, both go dark alike. Each case is read on the deferred path
// (the flag in the G-buffer's normal target) and on the forward path (the
// draw's uniform), and the two must agree.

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

constexpr const char *kMaterialPath = "assets/materials/receiver_white.mat";
constexpr const char *kMaterialGuid = "8d3c1e2f-4a5b-4c6d-8e7f-9a0b1c2d3e4f";

/// A lit point the shadow would cover is brighter than a shadowed one by
/// more than a quarter of the range a display shows; a shadowed one keeps
/// only the 0.03 ambient term, a few code values.
constexpr double kMinLit = 64.0;
/// What two points one light lights alike, or the two paths, may differ
/// by: the 8-bit G-buffer albedo against the forward path's float uniform,
/// about one code value, and rounding in the tonemap.
constexpr double kTolerance = 4.0;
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
  return !ec &&
         write_text(std::string(kMaterialPath) + ".meta",
                    std::string("{\"schemaVersion\": 1, \"guid\": \"") +
                        kMaterialGuid + "\"}\n") &&
         write_text(kMaterialPath,
                    "{\"version\":4,\"shadingModel\":\"pbr\","
                    "\"albedo\":[1,1,1],\"metallic\":0,\"roughness\":1}");
}

void remove_project_files() {
  std::error_code ec{};
  std::filesystem::remove(kMaterialPath, ec);
  std::filesystem::remove(std::string(kMaterialPath) + ".meta", ec);
}

double block_level(const CapturedFrame &frame, int cx, int cy, int r) noexcept {
  double sum = 0.0;
  int count = 0;
  for (int y = cy - r; y <= cy + r; ++y) {
    for (int x = cx - r; x <= cx + r; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sum += frame.channel(static_cast<std::uint32_t>(x),
                             static_cast<std::uint32_t>(y), c);
        ++count;
      }
    }
  }
  return sum / static_cast<double>(count);
}

/// The two sampled floor points' levels.
struct Points final {
  double left = -1.0;
  double right = -1.0;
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
  return {block_level(frame, static_cast<int>(cx - offset), cy, 3),
          block_level(frame, static_cast<int>(cx + offset), cy, 3)};
}

/// A white box of `scale` centred at `position`.
Entity add_box(World &world, const engine::math::Vec3 &position,
               const engine::math::Vec3 &scale, bool castShadows,
               bool receiveShadows) {
  engine::runtime::Transform transform{};
  transform.position = position;
  transform.scale = scale;
  const Entity box = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId =
      engine::content::make_asset_id_from_path(kMaterialPath);
  mesh.castShadows = castShadows;
  mesh.receiveShadows = receiveShadows;
  return ((box != kInvalidEntity) && world.add_mesh_component(box, mesh))
             ? box
             : kInvalidEntity;
}

/// The points on the deferred, then the forward path.
struct BothPaths final {
  Points deferred{};
  Points forward{};
};

BothPaths read_both(engine::EnginePipeline &pipeline, const char *name) {
  using engine::tests::checked;
  BothPaths both{};
  checked(engine::core::cvar_set_bool("r_deferred", true), "r_deferred");
  both.deferred = read_points(pipeline, name);
  checked(engine::core::cvar_set_bool("r_deferred", false), "r_deferred");
  both.forward = read_points(pipeline, name);
  std::printf("%s: deferred left %.1f right %.1f, forward left %.1f right "
              "%.1f\n",
              name, both.deferred.left, both.deferred.right, both.forward.left,
              both.forward.right);
  return both;
}

/// Checks one case: with `rightLit` the right point outshines the left by
/// at least kMinLit on both paths, else the two match; and the paths agree.
int check_case(const BothPaths &both, bool rightLit, int code) noexcept {
  if ((both.deferred.left < 0.0) || (both.forward.left < 0.0)) {
    return code;
  }
  for (const Points *points : {&both.deferred, &both.forward}) {
    const double rightOver = points->right - points->left;
    const bool ok = rightLit ? (rightOver >= kMinLit)
                             : (std::fabs(rightOver) <= kTolerance);
    if (!ok) {
      std::fprintf(stderr, "FAIL: case %d shadows the wrong tiles\n", code);
      return code + 1;
    }
  }
  if ((std::fabs(both.deferred.left - both.forward.left) > kTolerance) ||
      (std::fabs(both.deferred.right - both.forward.right) > kTolerance)) {
    std::fprintf(stderr, "FAIL: case %d differs between the paths\n", code);
    return code + 2;
  }
  return 0;
}

void set_quiet_post() {
  using engine::tests::checked;
  checked(engine::core::cvar_set_bool("r_shadows", true), "r_shadows");
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::math::Vec3;
  set_quiet_post();
  // The tiles' tops at y = 0, meeting at x = 0; the slab's shadow, along
  // a sun that drops one unit for each it moves forward, lands on z in
  // [-0.7, 0.7] across both, where the camera sees past the slab.
  const Vec3 tileScale(2.0F, 0.1F, 4.0F);
  const Entity right =
      add_box(world, Vec3(1.0F, -0.05F, 0.0F), tileScale, false, false);
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = Vec3(0.0F, -0.7071068F, 0.7071068F);
  light.intensity = 2.0F;
  if ((add_box(world, Vec3(-1.0F, -0.05F, 0.0F), tileScale, false, true) ==
       kInvalidEntity) ||
      (right == kInvalidEntity) ||
      (add_box(world, Vec3(0.0F, 1.5F, -1.5F), Vec3(2.4F, 0.2F, 1.2F), true,
               true) == kInvalidEntity) ||
      (sun == kInvalidEntity) || !world.add_light_component(sun, light) ||
      !engine::tests::look_from(world, Vec3(0.0F, kCameraHeight, kCameraBack),
                                Vec3(0.0F, 0.0F, 0.0F))) {
    return 10;
  }
  const BothPaths oneReceives = read_both(pipeline, "receive_left.tga");
  if (oneReceives.deferred.left < 0.0) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  if (const int result = check_case(oneReceives, true, 20); result != 0) {
    return result;
  }
  engine::runtime::MeshComponent mesh{};
  if (!world.get_mesh_component(right, &mesh)) {
    return 11;
  }
  mesh.receiveShadows = true;
  if (!world.remove_mesh_component(right) ||
      !world.add_mesh_component(right, mesh)) {
    return 12;
  }
  return check_case(read_both(pipeline, "receive_both.tga"), false, 30);
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test material\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("receive_shadows_gpu_test", &run);
  remove_project_files();
  return result;
}

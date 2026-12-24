// Verifies on a real render device that a Post Volume finishes the game
// view while its camera stands in the box, and blends over its blend
// distance (#1408).
//
// One unlit surface of linear 0.18 fills the frame, finished by the
// neutral display transform with bloom, auto exposure, FXAA and fog off,
// so the centre's level depends on the exposure alone. The levels at
// r_exposure 1, 2 and 4 with no volume in range are measured first. A
// volume naming a profile of exposure 4, its box 1 m about a point 20 m
// along x and its blend distance 2 m, then gives:
//
//   * a camera at the origin, far outside: the level at exposure 1;
//   * a camera in the box: the level at exposure 4;
//   * a camera 1 m past the box, half way through the blend: half the
//     weight, one of the profile's two stops over the cvar's, so the level
//     at exposure 2.
//
// Then the camera, far from the volume, names the same profile itself, and
// a preferred camera naming none takes over at blend speed 1 (#1505).
// Half a second of fixed steps in, with the clock then held, the view is
// half way from the profile's exposure to the cvar's: the level at
// exposure 2 again. Once the hand-over is done, the level at exposure 1.
//
// The profile and its sidecar are written into the asset directory before
// bootstrap, where the catalogue finds them.

#include "../cvar_int.h"
#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"
#include "engine/core/simulation_clock.h"

#include <cmath>
#include <cstdint>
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

constexpr const char *kMaterialPath = "assets/materials/post_volume_grey.mat";
constexpr const char *kProfilePath = "assets/post_volume_bright.postprofile";
constexpr const char *kMaterialGuid = "5d2a8c41-7f63-4e19-b0a2-3e8c1d9f6a11";
constexpr const char *kProfileGuid = "8f3b1e62-2c74-4a0d-9b15-6c7e2a4d8f12";

/// Where the volume's box is centred along x, in metres.
constexpr float kVolumeX = 20.0F;
/// Tolerance in 8-bit levels: half a level for the final target's
/// rounding, half for the device's pow arithmetic, as post_profile_gpu
/// allows.
constexpr double kLevelTolerance = 1.0;

bool write_text(const std::string &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  return !ec &&
         write_text(std::string(kMaterialPath) + ".meta",
                    meta(kMaterialGuid)) &&
         write_text(kMaterialPath, "{\"version\":4,\"shadingModel\":\"unlit\","
                                   "\"albedo\":[0.18,0.18,0.18]}") &&
         write_text(std::string(kProfilePath) + ".meta", meta(kProfileGuid)) &&
         write_text(kProfilePath, "{\"version\": 1, \"tonemap\": \"neutral\", "
                                  "\"exposure\": 4}\n");
}

void remove_project_files() {
  std::error_code ec{};
  for (const char *path : {kMaterialPath, kProfilePath}) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

double centre_level(const CapturedFrame &frame) noexcept {
  const int cx = static_cast<int>(frame.width / 2U);
  const int cy = static_cast<int>(frame.height / 2U);
  double sum = 0.0;
  int count = 0;
  for (int y = cy - 4; y <= cy + 4; ++y) {
    for (int x = cx - 4; x <= cx + 4; ++x) {
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        sum += frame.channel(static_cast<std::uint32_t>(x),
                             static_cast<std::uint32_t>(y), c);
        ++count;
      }
    }
  }
  return sum / static_cast<double>(count);
}

/// The wall: a grey slab wide enough to fill the view from anywhere along
/// x the camera stands.
bool author_scene(World &world) {
  engine::runtime::Transform wall{};
  wall.position = engine::math::Vec3(kVolumeX, 0.0F, -4.0F);
  wall.scale = engine::math::Vec3(200.0F, 200.0F, 1.0F);
  const Entity entity = world.create_scene_object(wall);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId =
      engine::content::make_asset_id_from_path(kMaterialPath);
  return (entity != kInvalidEntity) && world.add_mesh_component(entity, mesh);
}

Entity add_camera(World &world) {
  const Entity owner = world.create_scene_object(engine::runtime::Transform{});
  engine::runtime::CameraComponent camera{};
  camera.blendSpeed = 1000.0F;
  camera.priority = 10.0F;
  return ((owner != kInvalidEntity) &&
          world.add_camera_component(owner, camera))
             ? owner
             : kInvalidEntity;
}

bool add_volume(World &world) {
  engine::runtime::Transform at{};
  at.position = engine::math::Vec3(kVolumeX, 0.0F, 0.0F);
  const Entity entity = world.create_scene_object(at);
  engine::runtime::PostVolumeComponent volume{};
  static_cast<void>(
      engine::content::parse_asset_guid(kProfileGuid, &volume.profileRef.guid));
  volume.halfExtents = engine::math::Vec3(1.0F, 1.0F, 1.0F);
  volume.blendDistance = 2.0F;
  return (entity != kInvalidEntity) && world.add_post_volume(entity, volume);
}

/// The centre's level with the camera at `x` metres along the x axis;
/// negative when the device gave no readback.
double level_at(engine::EnginePipeline &pipeline, World &world, Entity camera,
                float x) noexcept {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(x, 0.0F, 0.0F);
  CapturedFrame frame{};
  if (!world.add_transform(camera, transform) ||
      !engine::tests::settle_frames(pipeline, 8) ||
      !engine::tests::capture_presented_frame(pipeline, "post_volume.tga",
                                              &frame)) {
    return -1.0;
  }
  return centre_level(frame);
}

/// The cvar exposures' reference levels, the camera far from any volume.
bool reference_levels(engine::EnginePipeline &pipeline, World &world,
                      Entity camera, double levels[3]) noexcept {
  const float exposures[3] = {1.0F, 2.0F, 4.0F};
  for (int i = 0; i < 3; ++i) {
    engine::tests::checked(
        engine::core::cvar_set_float("r_exposure", exposures[i]), "r_exposure");
    levels[i] = level_at(pipeline, world, camera, 0.0F);
    if (levels[i] < 0.0) {
      return false;
    }
  }
  engine::tests::checked(engine::core::cvar_set_float("r_exposure", 1.0F),
                         "r_exposure");
  return true;
}

/// The level after `steps` fixed steps, the clock then held so the
/// readback's frames move nothing; negative without a readback.
double level_after_steps(engine::EnginePipeline &pipeline, int steps) noexcept {
  CapturedFrame frame{};
  const bool ran =
      pipeline.set_frame_delta_override(engine::core::kFixedDeltaSeconds) &&
      engine::tests::settle_frames(pipeline, steps) &&
      pipeline.set_frame_delta_override(0.0) &&
      engine::tests::settle_frames(pipeline, 4) &&
      engine::tests::capture_presented_frame(pipeline, "post_volume.tga",
                                             &frame);
  pipeline.clear_frame_delta_override();
  return ran ? centre_level(frame) : -1.0;
}

int check(const char *name, double level, double expected) noexcept {
  std::printf("post_volume_gpu_test: %s -> %.2f (expected %.2f)\n", name, level,
              expected);
  return (std::fabs(level - expected) > kLevelTolerance) ? 1 : 0;
}

/// The hand-over: `camera` at the origin names the bright profile, then a
/// preferred camera naming none takes over at blend speed 1.
int check_hand_over(engine::EnginePipeline &pipeline, World &world,
                    Entity camera, const double reference[3]) noexcept {
  static_cast<void>(engine::content::parse_asset_guid(
      kProfileGuid,
      &world.get_camera_component_ptr(camera)->postProfileRef.guid));
  int failures = check("camera naming the profile",
                       level_at(pipeline, world, camera, 0.0F), reference[2]);
  const Entity next = add_camera(world);
  engine::runtime::CameraComponent *preferred =
      world.get_camera_component_ptr(next);
  if (preferred == nullptr) {
    return failures + 1;
  }
  preferred->priority = 20.0F;
  preferred->blendSpeed = 1.0F;
  failures += check("half way through the hand-over",
                    level_after_steps(pipeline, 30), reference[1]);
  failures += check("after the hand-over", level_after_steps(pipeline, 60),
                    reference[0]);
  return failures;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_bool("r_deferred", false), "r_deferred");
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");
  checked(engine::tests::set_cvar_int("r_tonemap_operator", 3),
          "r_tonemap_operator");
  const Entity camera = add_camera(world);
  if (!author_scene(world) || (camera == kInvalidEntity)) {
    return 10;
  }
  double reference[3] = {};
  if (!reference_levels(pipeline, world, camera, reference)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  if ((reference[2] - reference[0]) < 20.0) {
    std::fprintf(stderr, "FAIL: the exposure does not reach the image\n");
    return 11;
  }
  if (!add_volume(world)) {
    return 12;
  }
  int failures = 0;
  failures += check("camera far outside the volume",
                    level_at(pipeline, world, camera, 0.0F), reference[0]);
  failures += check("camera in the volume",
                    level_at(pipeline, world, camera, kVolumeX), reference[2]);
  failures +=
      check("camera half way through the blend",
            level_at(pipeline, world, camera, kVolumeX + 2.0F), reference[1]);
  failures += check_hand_over(pipeline, world, camera, reference);
  if (failures != 0) {
    std::fprintf(stderr, "FAIL: %d phase(s) finished the image wrongly\n",
                 failures);
    return 13;
  }
  return 0;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test assets\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("post_volume_gpu_test", &run);
  remove_project_files();
  return result;
}

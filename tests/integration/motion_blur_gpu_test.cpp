// Verifies on a real render device that a camera's motion blur smears
// what moves on screen along its motion, by the shutter's share of it,
// and leaves what does not move untouched:
//
// 1. A white square in front of a black wall, unlit, through a camera
//    with no Post Profile: its edges are steps a pixel or two wide.
// 2. Through a profile with motion blur, with nothing moving, the frame
//    is the same as without it, pixel for pixel.
// 3. The square moving kStepPixels a frame to the right under the still
//    camera (its own velocity, from the velocity pass): its left and right
//    edges each spread over about the shutter's share of that motion,
//    while its top and bottom edges, along the motion, stay sharp.
// 4. The camera panning so the still square crosses the screen at the
//    same speed (the camera's motion, from each pixel's depth): the same.
// 5. A cut to a second camera with the same profile, standing elsewhere
//    (#1705): its first frame is the one it settles to, pixel for pixel.
//
// Every frame runs one fixed step, so each draws the scene exactly where
// that frame put it.

#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"
#include "engine/core/simulation_clock.h"

#include <algorithm>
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

constexpr const char *kWhitePath = "assets/materials/motion_blur_white.mat";
constexpr const char *kBlackPath = "assets/materials/motion_blur_black.mat";
constexpr const char *kProfilePath = "assets/motion_blur_test.postprofile";
constexpr const char *kWhiteGuid = "d6f84a53-0b17-4c9e-8245-8eb13a6f0d64";
constexpr const char *kBlackGuid = "e7a95b64-1c28-4daf-9356-9fc24b7a1e75";
constexpr const char *kProfileGuid = "f8b06c75-2d39-4eb0-a467-a0d35c8b2f86";

/// The shutter's share of the frame the profile sets.
constexpr float kShutter = 0.5F;
/// How far the square crosses the screen each frame, in pixels.
constexpr float kStepPixels = 24.0F;
/// Frames of motion before a capture, so the velocity is steady.
constexpr int kMotionFrames = 6;
/// The square's distance to its front face, and half its side, in metres.
constexpr float kDistance = 3.975F;
constexpr float kHalf = 0.5F;
/// The Camera's default vertical field of view.
constexpr float kFovRadians = 1.0471975512F;
/// A pixel is on an edge's transition when its level lies between these
/// shares of white: wide, so the transition measured is the whole smear
/// and not the part the tonemap's curve leaves steep.
constexpr double kTransitionLow = 0.02;
constexpr double kTransitionHigh = 0.98;
/// A step drawn sharp spans at most this many transition pixels per edge.
constexpr int kSharpEdge = 2;
/// A smeared edge's transition, as a multiple of the smear's length L: a
/// smear spreads an edge over L, half either side of where it was; a blur
/// unrelated to the motion falls outside this bracket.
constexpr double kMinSpread = 0.6;
constexpr double kMaxSpread = 1.4;

bool write_text(const std::string &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

std::string unlit(const char *value) {
  return std::string("{\"version\":4,\"shadingModel\":\"unlit\",\"albedo\":[") +
         value + "," + value + "," + value + "]}";
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  char profile[160] = {};
  std::snprintf(profile, sizeof(profile),
                "{\"version\": 1, \"motionBlur\": {\"enabled\": true, "
                "\"shutter\": %g, \"maxBlur\": 0.1}}",
                static_cast<double>(kShutter));
  return !ec &&
         write_text(std::string(kWhitePath) + ".meta", meta(kWhiteGuid)) &&
         write_text(std::string(kBlackPath) + ".meta", meta(kBlackGuid)) &&
         write_text(std::string(kProfilePath) + ".meta", meta(kProfileGuid)) &&
         write_text(kWhitePath, unlit("1")) &&
         write_text(kBlackPath, unlit("0")) &&
         write_text(kProfilePath, profile);
}

void remove_project_files() {
  std::error_code ec{};
  for (const char *path : {kWhitePath, kBlackPath, kProfilePath}) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

engine::runtime::Transform at(float x, float y, float z, float sx, float sy,
                              float sz) {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(x, y, z);
  transform.scale = engine::math::Vec3(sx, sy, sz);
  return transform;
}

Entity add_box(World &world, const engine::runtime::Transform &transform,
               const char *material) {
  const Entity entity = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId = engine::content::make_asset_id_from_path(material);
  return ((entity != kInvalidEntity) && world.add_mesh_component(entity, mesh))
             ? entity
             : kInvalidEntity;
}

/// The scene's three entities.
struct Scene final {
  Entity camera = kInvalidEntity;
  Entity square = kInvalidEntity;
};

engine::runtime::Transform square_at(float x) {
  return at(x, 0.0F, -kDistance - 0.025F, kHalf * 2.0F, kHalf * 2.0F, 0.05F);
}

bool author_scene(World &world, Scene *out) {
  out->camera = world.create_scene_object(engine::runtime::Transform{});
  engine::runtime::CameraComponent lens{};
  lens.blendSpeed = 100000.0F;
  lens.farPlane = 50.0F;
  out->square = add_box(world, square_at(0.0F), kWhitePath);
  return (out->camera != kInvalidEntity) &&
         world.add_camera_component(out->camera, lens) &&
         (add_box(world, at(0.0F, 0.0F, -12.0F, 60.0F, 60.0F, 0.1F),
                  kBlackPath) != kInvalidEntity) &&
         (out->square != kInvalidEntity);
}

double level_at(const CapturedFrame &frame, std::uint32_t x,
                std::uint32_t y) noexcept {
  return (frame.channel(x, y, 0U) + frame.channel(x, y, 1U) +
          frame.channel(x, y, 2U)) /
         3.0;
}

bool between(double level, double white) noexcept {
  return (level > kTransitionLow * white) && (level < kTransitionHigh * white);
}

/// The square's edges in one frame: the transition pixels along the
/// middle row (its left and right edges, across the motion) and along the
/// column through its middle (its top and bottom edges, along the
/// motion), each halved to one edge's.
struct Edges final {
  double across = 0.0;
  double along = 0.0;
  double white = 0.0;
};

Edges measure_edges(const CapturedFrame &frame, double white) noexcept {
  const std::uint32_t row = frame.height / 2U;
  int across = 0;
  std::uint32_t first = frame.width;
  std::uint32_t last = 0U;
  for (std::uint32_t x = 0U; x < frame.width; ++x) {
    const double level = level_at(frame, x, row);
    across += between(level, white) ? 1 : 0;
    if (level > 0.5 * white) {
      first = std::min(first, x);
      last = std::max(last, x);
    }
  }
  const std::uint32_t column = (first <= last) ? (first + last) / 2U : 0U;
  int along = 0;
  for (std::uint32_t y = 0U; y < frame.height; ++y) {
    along += between(level_at(frame, column, y), white) ? 1 : 0;
  }
  Edges edges{};
  edges.across = 0.5 * across;
  edges.along = 0.5 * along;
  edges.white = level_at(frame, column, row);
  return edges;
}

/// One pixel's width in metres at the square's front face.
float pixel_metres(std::uint32_t height) noexcept {
  return 2.0F * kDistance * std::tan(0.5F * kFovRadians) /
         static_cast<float>(height);
}

/// Runs `frames` frames, calling `move` with each frame's number first;
/// then captures a frame that also moves. False when a frame fails.
template <typename Move>
bool capture_moving(engine::EnginePipeline &pipeline, int frames, Move move,
                    CapturedFrame *out) noexcept {
  int frame = 0;
  for (; frame < frames; ++frame) {
    if (!move(frame) || !engine::tests::settle_frames(pipeline, 1)) {
      return false;
    }
  }
  const char *path = "motion_blur.tga";
  std::error_code ec{};
  std::filesystem::remove(path, ec);
  if (!engine::renderer::render_device_bgfx_request_screenshot(path)) {
    return false;
  }
  for (int extra = 0; extra < 16; ++extra, ++frame) {
    if (!move(frame) || !engine::tests::settle_frames(pipeline, 1)) {
      return false;
    }
    if (std::filesystem::exists(path, ec) &&
        engine::tests::load_captured_tga(path, out)) {
      return true;
    }
  }
  return false;
}

/// Whether `edges` are smeared across the motion by about the shutter's
/// share of a step and stay sharp along it.
bool smeared(const Edges &edges) noexcept {
  const double smear = static_cast<double>(kShutter * kStepPixels);
  return (edges.across >= kMinSpread * smear) &&
         (edges.across <= kMaxSpread * smear) &&
         (edges.along <= static_cast<double>(kSharpEdge));
}

int check_still(engine::EnginePipeline &pipeline, World &world,
                const Scene &scene, double *outWhite) noexcept {
  CapturedFrame plain{};
  CapturedFrame profiled{};
  if (!engine::tests::settle_frames(pipeline, 4) ||
      !engine::tests::capture_presented_frame(pipeline, "motion_blur.tga",
                                              &plain)) {
    return -1;
  }
  const Edges sharp = measure_edges(plain, 230.0);
  *outWhite = sharp.white;
  engine::core::AssetRef profile{};
  static_cast<void>(engine::content::parse_asset_guid(kProfileGuid,
                                                      &profile.guid));
  world.get_camera_component_ptr(scene.camera)->postProfileRef = profile;
  if (!engine::tests::settle_frames(pipeline, 4) ||
      !engine::tests::capture_presented_frame(pipeline, "motion_blur.tga",
                                              &profiled)) {
    return 20;
  }
  const double change = engine::tests::mean_abs_difference(
      plain, profiled, 0U, 0U, plain.width, plain.height);
  std::printf("motion_blur_gpu_test: still edges %.1f across, %.1f along; "
              "white %.1f; with the profile the frame changes by %.4f\n",
              sharp.across, sharp.along, sharp.white, change);
  if ((sharp.white < 150.0) || (sharp.across > kSharpEdge) ||
      (sharp.along > kSharpEdge)) {
    std::fprintf(stderr, "FAIL: the still square's edges are not sharp\n");
    return 21;
  }
  if (change != 0.0) {
    std::fprintf(stderr, "FAIL: motion blur changed a frame with nothing "
                         "moving\n");
    return 22;
  }
  return 0;
}

int check_object_motion(engine::EnginePipeline &pipeline, World &world,
                        const Scene &scene, double white,
                        float metres) noexcept {
  CapturedFrame frame{};
  const auto move = [&](int step) {
    return world.add_transform(
        scene.square,
        square_at(metres * kStepPixels * static_cast<float>(step + 1)));
  };
  if (!capture_moving(pipeline, kMotionFrames, move, &frame)) {
    return 30;
  }
  const Edges edges = measure_edges(frame, white);
  std::printf("motion_blur_gpu_test: moving square edges %.1f across, %.1f "
              "along (smear %.1f)\n",
              edges.across, edges.along,
              static_cast<double>(kShutter * kStepPixels));
  if (!smeared(edges)) {
    std::fprintf(stderr, "FAIL: the moving square was not smeared along its "
                         "own motion\n");
    return 31;
  }
  return world.add_transform(scene.square, square_at(0.0F)) ? 0 : 32;
}

int check_camera_motion(engine::EnginePipeline &pipeline, World &world,
                        const Scene &scene, double white,
                        float metres) noexcept {
  CapturedFrame frame{};
  const auto move = [&](int step) {
    return world.add_transform(
        scene.camera, at(-metres * kStepPixels * static_cast<float>(step + 1),
                         0.0F, 0.0F, 1.0F, 1.0F, 1.0F));
  };
  if (!capture_moving(pipeline, kMotionFrames, move, &frame)) {
    return 40;
  }
  const Edges edges = measure_edges(frame, white);
  std::printf("motion_blur_gpu_test: panned square edges %.1f across, %.1f "
              "along\n",
              edges.across, edges.along);
  if (!smeared(edges)) {
    std::fprintf(stderr, "FAIL: the camera's motion did not smear the "
                         "square\n");
    return 41;
  }
  return 0;
}

/// Prefers a second camera with the first one's profile and no blend, half
/// a metre to its side.
bool cut_to_second(World &world, const Scene &scene) noexcept {
  engine::runtime::Transform place{};
  engine::runtime::CameraComponent lens{};
  if (!world.get_transform(scene.camera, &place) ||
      !world.get_camera_component(scene.camera, &lens)) {
    return false;
  }
  place.position.x += 0.5F;
  lens.priority += 1.0F;
  lens.blendSpeed = 0.0F;
  const Entity second = world.create_scene_object(place);
  return (second != kInvalidEntity) && world.add_camera_component(second, lens);
}

int check_cut(engine::EnginePipeline &pipeline, World &world,
              const Scene &scene) noexcept {
  CapturedFrame before{};
  CapturedFrame first{};
  CapturedFrame settled{};
  const auto cut = [&](int frame) {
    return (frame > 0) || cut_to_second(world, scene);
  };
  if (!engine::tests::settle_frames(pipeline, 4) ||
      !engine::tests::capture_presented_frame(pipeline, "motion_blur.tga",
                                              &before) ||
      !capture_moving(pipeline, 0, cut, &first) ||
      !engine::tests::settle_frames(pipeline, 4) ||
      !engine::tests::capture_presented_frame(pipeline, "motion_blur.tga",
                                              &settled)) {
    return 50;
  }
  const auto change = [&settled](const CapturedFrame &frame) {
    return engine::tests::mean_abs_difference(frame, settled, 0U, 0U,
                                              frame.width, frame.height);
  };
  std::printf("motion_blur_gpu_test: the cut changes the frame by %.4f, the "
              "first one after it is %.4f from the settled one\n",
              change(before), change(first));
  if (change(before) < 1.0) {
    std::fprintf(stderr, "FAIL: the second camera shows the same picture\n");
    return 51;
  }
  if (change(first) != 0.0) {
    std::fprintf(stderr, "FAIL: the way between two cameras was smeared as "
                         "a movement\n");
    return 52;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_bool("r_deferred", false), "r_deferred");
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_bool("r_taa", false), "r_taa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");
  checked(engine::core::cvar_set_float("r_exposure", 1.0F), "r_exposure");

  Scene scene{};
  if (!author_scene(world, &scene)) {
    return 10;
  }
  double white = 0.0;
  const int still = check_still(pipeline, world, scene, &white);
  if (still < 0) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  if (still != 0) {
    return still;
  }
  CapturedFrame probe{};
  if (!engine::tests::capture_presented_frame(pipeline, "motion_blur.tga",
                                              &probe)) {
    return 11;
  }
  const float metres = pixel_metres(probe.height);
  if (!pipeline.set_frame_delta_override(engine::core::kFixedDeltaSeconds)) {
    return 12;
  }
  int result = check_object_motion(pipeline, world, scene, white, metres);
  if (result == 0) {
    result = check_camera_motion(pipeline, world, scene, white, metres);
  }
  if (result == 0) {
    result = check_cut(pipeline, world, scene);
  }
  pipeline.clear_frame_delta_override();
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
      engine::tests::run_gpu_scene_test("motion_blur_gpu_test", &run);
  remove_project_files();
  return result;
}

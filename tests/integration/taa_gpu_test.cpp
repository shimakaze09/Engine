// Verifies on a real render device that temporal anti-aliasing resolves
// edges, keeps what does not move exactly as it was, leaves no trail
// behind what goes, and follows the camera:
//
// 1. Without it (and without FXAA), the edges of a white square turned 25
//    degrees against a black wall are aliased: almost no pixel lies
//    between black and white.
// 2. With it, after the jitter sequence has run a few times, the edges
//    hold many intermediate levels, while the square's interior and the
//    wall keep the levels they had without it.
// 3. When the square is removed, where it was is black again within the
//    frame or two the readback takes: the history is clipped to what the
//    current frame's neighbourhood allows. Fading out at the resolve's
//    one-in-ten feedback alone would leave it four-fifths white.
// 4. When the view cuts to a second camera a little to the side, the
//    edges stay resolved in the first frames after the cut: each pixel's
//    history is found where the camera's motion put it. Read in place,
//    the history would be the wrong side of each edge and clipped away.
//
// Forward, everything is unlit, so a level is the tonemap of an authored
// value and nothing depends on the light. With the argument "deferred" the
// same checks run on the deferred path with emissive surfaces of no albedo
// and no sky, so the G-buffer holds every surface and the scene depth is
// never carried over: the resolve must reproject by the G-buffer's depth.

#include "../gpu_scene_fixture.h"

#include "engine/math/quat.h"

#include <cmath>
#include <cstdlib>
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

constexpr const char *kWhitePath = "assets/materials/taa_white.mat";
constexpr const char *kBlackPath = "assets/materials/taa_black.mat";
constexpr const char *kWhiteGuid = "8f3e2a71-4b6c-4d95-a1e8-2c7b9d0f6a11";
constexpr const char *kBlackGuid = "1c9d4e82-6a3f-4b17-9e5c-7d2a8b4f0c22";

/// Levels from black or white within which a pixel counts as one of the
/// two rather than between them: well past rounding and the tonemap of a
/// fraction of a level.
constexpr double kLevelMargin = 24.0;
/// Edge pixels between black and white the resolve must produce: the
/// square's outline crosses well over a thousand rows and columns at the
/// test's size, and a resolved edge holds about one such pixel per row it
/// crosses.
constexpr int kMinResolvedEdgePixels = 400;
/// Edge pixels an aliased frame may hold: rasterization gives none; a few
/// allow for the device filtering the readback.
constexpr int kMaxAliasedEdgePixels = 40;
/// A converged interior or wall within this of its level without the
/// resolve: rounding plus the luminance compression's round trip.
constexpr double kInteriorTolerance = 1.5;
/// How far the edge pixels just after the cut may be from the settled
/// view's count, as a fraction of it. Reprojected, the history holds the
/// same edges; read in place it holds them where they were, and the frame
/// shows each edge twice, near double the count.
constexpr double kMaxCutEdgeChange = 0.25;
/// Where the square was, at most this level two frames after it goes.
constexpr double kMaxTrail = 12.0;

bool write_text(const std::string &path, const std::string &text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

/// The test's run: forward with unlit surfaces, or deferred with emissive
/// ones the G-buffer holds.
bool g_deferred = false;

/// A surface whose level is `value`: unlit, or emissive with no albedo.
std::string material(const char *value) {
  if (g_deferred) {
    return std::string("{\"version\":4,\"shadingModel\":\"pbr\","
                       "\"albedo\":[0,0,0],\"metallic\":0,"
                       "\"roughness\":1,\"emissive\":[") +
           value + "," + value + "," + value + "]}";
  }
  return std::string("{\"version\":4,\"shadingModel\":\"unlit\","
                     "\"albedo\":[") +
         value + "," + value + "," + value + "]}";
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  return !ec &&
         write_text(std::string(kWhitePath) + ".meta", meta(kWhiteGuid)) &&
         write_text(std::string(kBlackPath) + ".meta", meta(kBlackGuid)) &&
         write_text(kWhitePath, material("1")) &&
         write_text(kBlackPath, material("0"));
}

void remove_project_files() {
  std::error_code ec{};
  for (const char *path : {kWhitePath, kBlackPath}) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

Entity add_cube(World &world, const engine::runtime::Transform &transform,
                const char *material) {
  const Entity cube = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId = engine::content::make_asset_id_from_path(material);
  return ((cube != kInvalidEntity) && world.add_mesh_component(cube, mesh))
             ? cube
             : kInvalidEntity;
}

/// The black wall far behind, and the white square, turned about the view
/// axis, in front of it.
Entity author_scene(World &world) {
  engine::runtime::Transform wall{};
  wall.position = engine::math::Vec3(0.0F, 0.0F, -12.0F);
  wall.scale = engine::math::Vec3(40.0F, 40.0F, 1.0F);
  engine::runtime::Transform square{};
  square.position = engine::math::Vec3(0.0F, 0.0F, -4.0F);
  square.scale = engine::math::Vec3(1.6F, 1.6F, 0.2F);
  square.rotation = engine::math::from_axis_angle(
      engine::math::Vec3(0.0F, 0.0F, 1.0F), 0.436332F);
  if (add_cube(world, wall, kBlackPath) == kInvalidEntity) {
    return kInvalidEntity;
  }
  return add_cube(world, square, kWhitePath);
}

/// A Camera at `x` on the X axis looking down -Z at `priority`; cuts to
/// it at once when it is preferred.
bool add_camera(World &world, float x, float priority) {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(x, 0.0F, 0.0F);
  const Entity owner = world.create_scene_object(transform);
  engine::runtime::CameraComponent camera{};
  camera.blendSpeed = 100000.0F;
  camera.priority = priority;
  return (owner != kInvalidEntity) && world.add_camera_component(owner, camera);
}

double level_at(const CapturedFrame &frame, std::uint32_t x,
                std::uint32_t y) noexcept {
  return (frame.channel(x, y, 0U) + frame.channel(x, y, 1U) +
          frame.channel(x, y, 2U)) /
         3.0;
}

/// Pixels whose level lies between black and `white`, clear of both.
int edge_pixels(const CapturedFrame &frame, double white) noexcept {
  int count = 0;
  for (std::uint32_t y = 0U; y < frame.height; ++y) {
    for (std::uint32_t x = 0U; x < frame.width; ++x) {
      const double level = level_at(frame, x, y);
      count += ((level > kLevelMargin) && (level < white - kLevelMargin)) ? 1
                                                                          : 0;
    }
  }
  return count;
}

double centre_level(const CapturedFrame &frame) noexcept {
  return level_at(frame, frame.width / 2U, frame.height / 2U);
}

double corner_level(const CapturedFrame &frame) noexcept {
  return level_at(frame, frame.width / 8U, frame.height / 8U);
}

bool capture(engine::EnginePipeline &pipeline, int settle,
             CapturedFrame *out) noexcept {
  return engine::tests::settle_frames(pipeline, settle) &&
         engine::tests::capture_presented_frame(pipeline, "taa.tga", out);
}

int check_resolve(engine::EnginePipeline &pipeline, double *outWhite) noexcept {
  CapturedFrame aliased{};
  CapturedFrame resolved{};
  if (!capture(pipeline, 8, &aliased)) {
    return -1;
  }
  engine::tests::checked(engine::core::cvar_set_bool("r_taa", true), "r_taa");
  if (!capture(pipeline, 48, &resolved)) {
    return 20;
  }
  const double white = centre_level(aliased);
  *outWhite = white;
  const int aliasedEdges = edge_pixels(aliased, white);
  const int resolvedEdges = edge_pixels(resolved, white);
  std::printf("taa_gpu_test: white %.1f; edge pixels %d aliased, %d resolved; "
              "centre %.2f, wall %.2f\n",
              white, aliasedEdges, resolvedEdges, centre_level(resolved),
              corner_level(resolved));
  if ((white < 150.0) || (aliasedEdges > kMaxAliasedEdgePixels)) {
    std::fprintf(stderr, "FAIL: the reference frame is not aliased black and "
                         "white\n");
    return 21;
  }
  if (resolvedEdges < kMinResolvedEdgePixels) {
    std::fprintf(stderr, "FAIL: the resolve left the edges aliased\n");
    return 22;
  }
  if ((std::fabs(centre_level(resolved) - white) > kInteriorTolerance) ||
      (std::fabs(corner_level(resolved) - corner_level(aliased)) >
       kInteriorTolerance)) {
    std::fprintf(stderr, "FAIL: the resolve changed what does not move\n");
    return 23;
  }
  return 0;
}

int check_cut(engine::EnginePipeline &pipeline, World &world,
              double white) noexcept {
  if (!add_camera(world, 0.35F, 20.0F)) {
    return 30;
  }
  CapturedFrame cut{};
  CapturedFrame settled{};
  if (!capture(pipeline, 0, &cut) || !capture(pipeline, 48, &settled)) {
    return 31;
  }
  const int cutEdges = edge_pixels(cut, white);
  const int settledEdges = edge_pixels(settled, white);
  std::printf("taa_gpu_test: edge pixels just after the cut %d, settled %d\n",
              cutEdges, settledEdges);
  if (std::abs(cutEdges - settledEdges) >
      static_cast<int>(kMaxCutEdgeChange * settledEdges)) {
    std::fprintf(stderr, "FAIL: the frames after the cut hold other edges "
                         "than the settled view; the history was not "
                         "reprojected\n");
    return 32;
  }
  return 0;
}

int check_no_trail(engine::EnginePipeline &pipeline, World &world,
                   Entity square) noexcept {
  if (!world.remove_mesh_component(square)) {
    return 40;
  }
  CapturedFrame after{};
  if (!capture(pipeline, 0, &after)) {
    return 41;
  }
  const double trail = centre_level(after);
  std::printf("taa_gpu_test: where the square was %.2f\n", trail);
  if (trail > kMaxTrail) {
    std::fprintf(stderr, "FAIL: the square left a trail\n");
    return 42;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  using engine::tests::checked;
  checked(engine::core::cvar_set_bool("r_deferred", g_deferred), "r_deferred");
  if (g_deferred) {
    checked(engine::core::cvar_set_string("r_sky_model", "none"),
            "r_sky_model");
    checked(engine::core::cvar_set_bool("r_ssao", false), "r_ssao");
  }
  checked(engine::core::cvar_set_string("r_fog_mode", "off"), "r_fog_mode");
  checked(engine::core::cvar_set_bool("r_height_fog", false), "r_height_fog");
  checked(engine::core::cvar_set_bool("r_bloom", false), "r_bloom");
  checked(engine::core::cvar_set_bool("r_fxaa", false), "r_fxaa");
  checked(engine::core::cvar_set_bool("r_taa", false), "r_taa");
  checked(engine::core::cvar_set_bool("r_auto_exposure", false),
          "r_auto_exposure");
  checked(engine::core::cvar_set_float("r_exposure", 1.0F), "r_exposure");

  const Entity square = author_scene(world);
  if ((square == kInvalidEntity) || !add_camera(world, 0.0F, 10.0F)) {
    return 10;
  }
  double white = 0.0;
  const int resolve = check_resolve(pipeline, &white);
  if (resolve < 0) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  if (resolve != 0) {
    return resolve;
  }
  const int cut = check_cut(pipeline, world, white);
  return (cut != 0) ? cut : check_no_trail(pipeline, world, square);
}

} // namespace

int main(int argc, char **argv) {
  g_deferred = (argc > 1) && (std::string(argv[1]) == "deferred");
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test materials\n");
    remove_project_files();
    return 1;
  }
  const int result = engine::tests::run_gpu_scene_test("taa_gpu_test", &run);
  remove_project_files();
  return result;
}

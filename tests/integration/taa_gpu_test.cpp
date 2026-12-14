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
// 5. When the square moves one pixel a frame under the still camera, a
//    frame just after the motion matches the square resolved at rest in
//    the same place: each pixel's history is found through the square's
//    velocity. Reprojected by depth alone, it is read where the square no
//    longer is, and the edges trail.
// 6. When it moves on by 0.8 of a pixel a frame, the history is read
//    between texels every frame, and each read softens it a little, so
//    the edges cannot match the square at rest pixel for pixel. Their
//    mean error stays within what the resolve's filter and weights allow
//    (kMaxFractionalEdgeError): a bilinear read, or the usual weight
//    where the motion is a fraction of a pixel, softens them past it.
//
// Forward, everything is unlit, so a level is the tonemap of an authored
// value and nothing depends on the light. With the argument "deferred" the
// same checks run on the deferred path with emissive surfaces of no albedo
// and no sky, so the G-buffer holds every surface and the scene depth is
// never carried over: the resolve must reproject by the G-buffer's depth.
// With the argument "masked" they run forward with the square alpha-masked
// (#1415): an opacity mask cuts its four corners out, so the wall shows
// through them. Check 5 then holds only if the velocity pass draws the
// masked square, cut-outs and all; left to the depth reprojection, as a
// masked surface was, its edges trail like any surface with no velocity.
// With the argument "foliage" they run forward with the square a lit
// foliage instance swaying in the wind (#1415), its top edge tilting while
// its base holds. The clock stands still through checks 1 to 4, so the
// sway does too; for check 5 it runs, then stops, and the frame is
// compared with the same pose resolved at rest. The sway shears the edges
// by fractions of a pixel, so it is held to check 6's bound, which holds
// only if the velocity pass replays the sway. Check 6 does not run: the
// wind would keep the square from ever coming to rest.

#include "../gpu_scene_fixture.h"

#include "engine/core/mesh_asset.h"
#include "engine/core/simulation_clock.h"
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
constexpr const char *kMaskPath = "assets/textures/taa_mask.tga";
constexpr const char *kQuadPath = "assets/meshes/taa_mask_quad.mesh";
constexpr const char *kMaskGuid = "4e7b1c93-2d5a-4f8e-b6c1-9a3d5f7e2b48";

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
/// Frames the square moves for, one pixel each: long enough for the
/// resolve to hold nothing from before the motion.
constexpr int kMotionFrames = 24;
/// Levels by which a pixel of a frame just after the motion may differ
/// from the square resolved at rest in the same place before it counts as
/// different: past the jitter's frame-to-frame noise on a resolved edge.
constexpr double kMotionMismatchLevels = 48.0;
/// Pixels just after the motion that may differ so, as a fraction of the
/// resolved edge pixels.
constexpr double kMaxMotionMismatch = 0.1;
/// A pixel is on an edge while its coverage, its level over the white's,
/// lies more than this from 0 and from 1.
constexpr double kEdgeCoverageMargin = 0.02;
/// The mean coverage error, over the edge pixels of either frame, that a
/// frame just after motion by a fraction of a pixel may hold against the
/// square at rest, per edge pixel at rest. A 1D model of the resolve
/// (Catmull-Rom history, the eight Halton jitters, min/max clipping, the
/// current weight rising from 0.1 to 0.3 with the motion's fraction of a
/// pixel), moving an edge 0.8 of a pixel a frame for 24 frames over 80
/// sub-pixel starting places, holds 0.197; the same model gives 0.271
/// with the weight left at 0.1 and 0.307 with a bilinear read. The
/// square's slanted edges, crossed by both axes, only spread its error
/// over more pixels (0.170 measured with lavapipe, 2026-12-15).
constexpr double kMaxFractionalEdgeError = 0.2;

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
/// ones the G-buffer holds; and, forward, the square alpha-masked.
bool g_deferred = false;
bool g_masked = false;
bool g_foliage = false;
/// The wind the foliage square sways in for check 5, in metres.
constexpr float kFoliageWind = 0.3F;
/// The presented frame's height in pixels, read from the first capture.
std::uint32_t g_height = 1U;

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

/// The square's material: white, and for the masked run cut by the mask.
std::string square_material() {
  if (!g_masked) {
    return material("1");
  }
  return std::string("{\"version\":4,\"shadingModel\":\"unlit\","
                     "\"albedo\":[1,1,1],\"alphaMode\":\"mask\","
                     "\"alphaCutoff\":0.5,\"textures\":{\"opacity\":\"") +
         kMaskGuid + "\"}}";
}

/// A 4 x 4 true-colour TGA, opaque white but for its four corner texels,
/// which are black: the mask that cuts the square's corners out.
bool write_mask() {
  std::string tga(18U, '\0');
  tga[2] = 2;   // uncompressed true colour
  tga[12] = 4;  // width
  tga[14] = 4;  // height
  tga[16] = 24; // bits per texel
  for (int y = 0; y < 4; ++y) {
    for (int x = 0; x < 4; ++x) {
      const bool corner = ((x == 0) || (x == 3)) && ((y == 0) || (y == 3));
      tga.append(3U, corner ? '\0' : static_cast<char>(255));
    }
  }
  return write_text(kMaskPath, tga);
}

/// A cooked v4 mesh of the builtin cube's front face, which the square
/// shows, with the texture coordinates the builtin cube lacks: u 0 to 1
/// left to right and v 0 to 1 top to bottom, so the mask lies across it.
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
  // clang-format off
  const float vertices[4 * 10] = {
      -0.5F, -0.5F, 0.5F,  0.0F, 0.0F, 1.0F,  0.0F, 1.0F,  0.0F, 1.0F,
       0.5F, -0.5F, 0.5F,  0.0F, 0.0F, 1.0F,  1.0F, 1.0F,  1.0F, 1.0F,
       0.5F,  0.5F, 0.5F,  0.0F, 0.0F, 1.0F,  1.0F, 0.0F,  1.0F, 0.0F,
      -0.5F,  0.5F, 0.5F,  0.0F, 0.0F, 1.0F,  0.0F, 0.0F,  0.0F, 0.0F,
  };
  // clang-format on
  const std::uint32_t indices[6] = {0U, 1U, 2U, 0U, 2U, 3U};
  std::string bytes{};
  bytes.append(reinterpret_cast<const char *>(&header), sizeof(header));
  bytes.append(reinterpret_cast<const char *>(&streams), sizeof(streams));
  bytes.append(reinterpret_cast<const char *>(&section), sizeof(section));
  bytes.append(reinterpret_cast<const char *>(vertices), sizeof(vertices));
  bytes.append(reinterpret_cast<const char *>(indices), sizeof(indices));
  return write_text(kQuadPath, bytes);
}

bool write_project_files() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  std::filesystem::create_directories("assets/textures", ec);
  std::filesystem::create_directories("assets/meshes", ec);
  return !ec &&
         write_text(std::string(kWhitePath) + ".meta", meta(kWhiteGuid)) &&
         write_text(std::string(kBlackPath) + ".meta", meta(kBlackGuid)) &&
         (!g_masked ||
          (write_mask() && write_quad_mesh() &&
           write_text(std::string(kMaskPath) + ".meta", meta(kMaskGuid)))) &&
         write_text(kWhitePath, square_material()) &&
         write_text(kBlackPath, material("0"));
}

void remove_project_files() {
  std::error_code ec{};
  for (const char *path : {kWhitePath, kBlackPath, kMaskPath, kQuadPath}) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

Entity add_cube(World &world, const engine::runtime::Transform &transform,
                const char *material, const char *meshPath = "builtin://cube") {
  const Entity cube = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path(meshPath);
  mesh.materialAssetId = engine::content::make_asset_id_from_path(material);
  return ((cube != kInvalidEntity) && world.add_mesh_component(cube, mesh))
             ? cube
             : kInvalidEntity;
}

/// The square's distance from the camera: its front face, 0.1 in front of
/// its centre at -4.
constexpr float kSquareDistance = 3.9F;

/// The white square at `x`, turned 25 degrees about the view axis.
engine::runtime::Transform square_at(float x) {
  engine::runtime::Transform square{};
  square.position = engine::math::Vec3(x, 0.0F, -4.0F);
  square.scale = engine::math::Vec3(1.6F, 1.6F, 0.2F);
  square.rotation = engine::math::from_axis_angle(
      engine::math::Vec3(0.0F, 0.0F, 1.0F), 0.436332F);
  return square;
}

/// The square as one foliage instance of the builtin cube, white, lit by a
/// light from the camera, in the wind.
Entity add_foliage_square(World &world) {
  const Entity square = world.create_scene_object(square_at(0.0F));
  engine::runtime::FoliagePatchComponent foliage{};
  foliage.meshAssetIds[0] =
      engine::content::make_asset_id_from_path("builtin://cube");
  foliage.instanceCount = 1U;
  foliage.albedo = engine::math::Vec3(1.0F, 1.0F, 1.0F);
  foliage.windStrength = kFoliageWind;
  foliage.windFrequency = 0.0F;
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = engine::math::Vec3(0.0F, 0.0F, -1.0F);
  light.intensity = 3.0F;
  return ((square != kInvalidEntity) && (sun != kInvalidEntity) &&
          world.add_foliage_patch_component(square, foliage) &&
          world.add_light_component(sun, light))
             ? square
             : kInvalidEntity;
}

/// The black wall far behind, and the white square in front of it.
Entity author_scene(World &world) {
  engine::runtime::Transform wall{};
  wall.position = engine::math::Vec3(0.0F, 0.0F, -12.0F);
  wall.scale = engine::math::Vec3(40.0F, 40.0F, 1.0F);
  if (add_cube(world, wall, kBlackPath) == kInvalidEntity) {
    return kInvalidEntity;
  }
  if (g_foliage) {
    return add_foliage_square(world);
  }
  return add_cube(world, square_at(0.0F), kWhitePath,
                  g_masked ? kQuadPath : "builtin://cube");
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
  g_height = aliased.height;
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

/// Pixels whose level differs by more than kMotionMismatchLevels between
/// two frames of one size.
int mismatched_pixels(const CapturedFrame &a, const CapturedFrame &b) noexcept {
  int count = 0;
  for (std::uint32_t y = 0U; y < a.height; ++y) {
    for (std::uint32_t x = 0U; x < a.width; ++x) {
      count += (std::fabs(level_at(a, x, y) - level_at(b, x, y)) >
                kMotionMismatchLevels)
                   ? 1
                   : 0;
    }
  }
  return count;
}

/// The summed coverage error between `moving` and `rest` over the pixels
/// on an edge in either, per edge pixel of `rest`.
double mean_edge_error(const CapturedFrame &moving, const CapturedFrame &rest,
                       double white) noexcept {
  double error = 0.0;
  int edges = 0;
  for (std::uint32_t y = 0U; y < rest.height; ++y) {
    for (std::uint32_t x = 0U; x < rest.width; ++x) {
      const double r = level_at(rest, x, y) / white;
      const double m = level_at(moving, x, y) / white;
      const bool restEdge =
          (r > kEdgeCoverageMargin) && (r < 1.0 - kEdgeCoverageMargin);
      const bool movingEdge =
          (m > kEdgeCoverageMargin) && (m < 1.0 - kEdgeCoverageMargin);
      error += (restEdge || movingEdge) ? std::fabs(m - r) : 0.0;
      edges += restEdge ? 1 : 0;
    }
  }
  return (edges > 0) ? (error / static_cast<double>(edges)) : 1.0;
}

/// Moves the square one pixel a frame for kMotionFrames frames; true when
/// every frame ran.
bool move_square(engine::EnginePipeline &pipeline, World &world, Entity square,
                 float start, float pixel) noexcept {
  for (int frame = 1; frame <= kMotionFrames; ++frame) {
    if (!world.add_transform(
            square, square_at(start + (pixel * static_cast<float>(frame)))) ||
        !engine::tests::settle_frames(pipeline, 1)) {
      return false;
    }
  }
  return true;
}

/// One fixed step a frame, so each frame draws the square exactly where
/// that frame put it, with no interpolation between steps.
/// The square's motion for check 5 or 6: from `start` metres along x, by
/// `pixels` of a pixel each frame.
struct Motion final {
  float start = 0.0F;
  float pixels = 1.0F;
};

/// Whether `motion` is the wind's: the foliage square holds its place and
/// sways, which shears its edges by fractions of a pixel.
bool swaying(Motion motion) noexcept {
  return g_foliage && (motion.pixels == 0.0F);
}

int check_motion(engine::EnginePipeline &pipeline, World &world, Entity square,
                 double white, Motion motion) noexcept {
  CapturedFrame moving{};
  CapturedFrame rest{};
  const float pixel = 2.0F * kSquareDistance * std::tan(0.5F * 1.0471975512F) /
                      static_cast<float>(g_height);
  // The sway stops where it is by stopping the clock, as the square's
  // motion stops by holding its transform.
  const bool ran =
      pipeline.set_frame_delta_override(engine::core::kFixedDeltaSeconds) &&
      (swaying(motion)
           ? (engine::tests::settle_frames(pipeline, kMotionFrames) &&
              pipeline.set_frame_delta_override(0.0))
           : move_square(pipeline, world, square, motion.start,
                         pixel * motion.pixels)) &&
      capture(pipeline, 0, &moving) && capture(pipeline, 48, &rest);
  pipeline.clear_frame_delta_override();
  if (!ran || (moving.width != rest.width) || (moving.height != rest.height)) {
    return 50;
  }
  if (swaying(motion) || (motion.pixels != std::round(motion.pixels))) {
    const double error = mean_edge_error(moving, rest, white);
    if (swaying(motion)) {
      std::printf("taa_gpu_test: after swaying in the wind, the edges "
                  "differ from the square at rest by %.3f of full coverage "
                  "each\n",
                  error);
    } else {
      std::printf("taa_gpu_test: after moving %.1f pixels a frame, the "
                  "edges differ from the square at rest by %.3f of full "
                  "coverage each\n",
                  static_cast<double>(motion.pixels), error);
    }
    if (error > kMaxFractionalEdgeError) {
      std::fprintf(stderr, "FAIL: the edges moving by a fraction of a pixel "
                           "softened past what the resolve allows\n");
      return 52;
    }
    return 0;
  }
  const int mismatched = mismatched_pixels(moving, rest);
  const int edges = edge_pixels(rest, white);
  std::printf("taa_gpu_test: after moving %.1f pixels a frame, %d pixels "
              "differ from the square resolved at rest, which has %d edge "
              "pixels\n",
              static_cast<double>(motion.pixels), mismatched, edges);
  if (mismatched > static_cast<int>(kMaxMotionMismatch * edges)) {
    std::fprintf(stderr, "FAIL: the moving square's edges were resolved from "
                         "where it no longer was\n");
    return 51;
  }
  return 0;
}

int check_no_trail(engine::EnginePipeline &pipeline, World &world,
                   Entity square) noexcept {
  if (!(g_foliage ? world.remove_foliage_patch_component(square)
                  : world.remove_mesh_component(square))) {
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
  if ((square == kInvalidEntity) || !add_camera(world, 0.0F, 10.0F) ||
      (g_foliage && !pipeline.set_frame_delta_override(0.0))) {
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
  if (cut != 0) {
    return cut;
  }
  const int motion = check_motion(pipeline, world, square, white,
                                  Motion{0.0F, g_foliage ? 0.0F : 1.0F});
  if (motion != 0) {
    return motion;
  }
  if (g_foliage) {
    // The wind keeps the square from ever being at rest while it moves.
    return check_no_trail(pipeline, world, square);
  }
  // On from where check 5 left it, a fraction of a pixel a frame.
  const float moved = 2.0F * kSquareDistance * std::tan(0.5F * 1.0471975512F) *
                      static_cast<float>(kMotionFrames) /
                      static_cast<float>(g_height);
  const int fractional =
      check_motion(pipeline, world, square, white, Motion{moved, 0.8F});
  return (fractional != 0) ? (fractional + 10)
                           : check_no_trail(pipeline, world, square);
}

} // namespace

int main(int argc, char **argv) {
  g_deferred = (argc > 1) && (std::string(argv[1]) == "deferred");
  g_masked = (argc > 1) && (std::string(argv[1]) == "masked");
  g_foliage = (argc > 1) && (std::string(argv[1]) == "foliage");
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test materials\n");
    remove_project_files();
    return 1;
  }
  const int result = engine::tests::run_gpu_scene_test("taa_gpu_test", &run);
  remove_project_files();
  return result;
}

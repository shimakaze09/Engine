// Verifies on a real render device that a camera's depth of field blurs
// by the thin-lens circle of confusion: what is at the focus distance stays
// sharp, and what is behind or in front of it blurs by about the circle
// its distance gives, as a lens of that focal length and aperture would.
//
// Three white squares stand in front of a black wall, all unlit: one at
// the 4 m focus distance, one 12 m away just in front of the wall, and a
// small one 1.5 m away. Through a camera with no Post Profile every edge
// is a step one or two pixels wide. Through an 85 mm f/1.8 profile focused
// at 4 m, the focused square's edge stays that sharp and its face keeps
// its level, while the far square's edge spreads over about its circle's
// radius and the near one's over the largest circle the pass draws.

#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"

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

constexpr const char *kWhitePath = "assets/materials/dof_white.mat";
constexpr const char *kBlackPath = "assets/materials/dof_black.mat";
constexpr const char *kProfilePath = "assets/dof_test.postprofile";
constexpr const char *kWhiteGuid = "a3c51f20-7d84-4e6b-9f12-5b8e0d3c7a31";
constexpr const char *kBlackGuid = "b4d62e31-8e95-4f7c-a023-6c9f1e4d8b42";
constexpr const char *kProfileGuid = "c5e73f42-9fa6-4a8d-b134-7da02f5e9c53";

/// The lens: 85 mm at f/1.8 focused at 4 m.
constexpr float kFocalLength = 85.0F;
constexpr float kFStop = 1.8F;
constexpr float kFocus = 4.0F;
/// The squares: centre x, y and distance, and half their side, in metres.
struct Square final {
  float x;
  float y;
  float distance;
  float half;
};
constexpr Square kFocused{-1.0F, 0.6F, 4.0F, 0.5F};
constexpr Square kFar{4.0F, 0.0F, 11.9F, 1.5F};
constexpr Square kNear{0.25F, -0.45F, 1.5F, 0.15F};
/// The Camera's default vertical field of view.
constexpr float kFovRadians = 1.0471975512F;
/// An edge drawn sharp spans at most this many pixels between a tenth and
/// nine tenths of the way from black to white: rasterization gives one,
/// the device's filtering of the readback may add one.
constexpr int kSharpEdge = 2;
/// A blurred edge's transition, as a multiple of its circle's radius.
constexpr double kMinSpread = 0.7;
constexpr double kMaxSpread = 2.0;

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
  char profile[256] = {};
  std::snprintf(profile, sizeof(profile),
                "{\"version\": 1, \"depthOfField\": {\"enabled\": true, "
                "\"focusDistance\": %g, \"fStop\": %g, \"focalLength\": %g}}",
                static_cast<double>(kFocus), static_cast<double>(kFStop),
                static_cast<double>(kFocalLength));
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

bool add_box(World &world, const engine::math::Vec3 &position,
             const engine::math::Vec3 &scale, const char *material) {
  engine::runtime::Transform transform{};
  transform.position = position;
  transform.scale = scale;
  const Entity entity = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId = engine::content::make_asset_id_from_path(material);
  return (entity != kInvalidEntity) && world.add_mesh_component(entity, mesh);
}

bool add_square(World &world, const Square &square) {
  return add_box(world,
                 engine::math::Vec3(square.x, square.y, -square.distance),
                 engine::math::Vec3(square.half * 2.0F, square.half * 2.0F,
                                    0.05F),
                 kWhitePath);
}

/// The scene and its camera; the camera's entity in `*outCamera`.
bool author_scene(World &world, Entity *outCamera) {
  const Entity camera = world.create_scene_object(engine::runtime::Transform{});
  engine::runtime::CameraComponent lens{};
  lens.blendSpeed = 1000.0F;
  lens.farPlane = 50.0F;
  *outCamera = camera;
  return (camera != kInvalidEntity) &&
         world.add_camera_component(camera, lens) &&
         add_box(world, engine::math::Vec3(0.0F, 0.0F, -12.0F),
                 engine::math::Vec3(60.0F, 60.0F, 0.1F), kBlackPath) &&
         add_square(world, kFocused) && add_square(world, kFar) &&
         add_square(world, kNear);
}

/// Where a point of the scene lands in the frame, in pixels.
void project(const CapturedFrame &frame, float x, float y, float distance,
             int *outX, int *outY) noexcept {
  const float tanHalf = std::tan(kFovRadians * 0.5F);
  const float aspect =
      static_cast<float>(frame.width) / static_cast<float>(frame.height);
  const float ndcX = x / (distance * tanHalf * aspect);
  const float ndcY = y / (distance * tanHalf);
  *outX =
      static_cast<int>((ndcX * 0.5F + 0.5F) * static_cast<float>(frame.width));
  *outY = static_cast<int>((0.5F - ndcY * 0.5F) *
                           static_cast<float>(frame.height));
}

double level_at(const CapturedFrame &frame, int x, int y) noexcept {
  const auto ux = static_cast<std::uint32_t>(x);
  const auto uy = static_cast<std::uint32_t>(y);
  return (frame.channel(ux, uy, 0U) + frame.channel(ux, uy, 1U) +
          frame.channel(ux, uy, 2U)) /
         3.0;
}

/// Pixels between a tenth and nine tenths of `white` along the row through
/// `square`'s centre, from its centre to past its right edge: the width of
/// that edge's transition.
int edge_width(const CapturedFrame &frame, const Square &square,
               double white) noexcept {
  int cx = 0;
  int cy = 0;
  int ex = 0;
  int ey = 0;
  project(frame, square.x, square.y, square.distance, &cx, &cy);
  project(frame, square.x + square.half, square.y, square.distance, &ex, &ey);
  const int end = std::min(static_cast<int>(frame.width) - 1,
                           ex + (ex - cx) + 40);
  int width = 0;
  for (int x = cx; x <= end; ++x) {
    const double level = level_at(frame, x, cy);
    width += ((level > 0.1 * white) && (level < 0.9 * white)) ? 1 : 0;
  }
  return width;
}

/// The circle of confusion's radius, in pixels, of a point `distance`
/// metres away, by the thin-lens formula, clamped to the largest drawn.
double expected_radius(const CapturedFrame &frame, float distance) noexcept {
  const double focal = kFocalLength * 0.001;
  const double aperture = focal / kFStop;
  const double height = static_cast<double>(frame.height);
  const double radius = aperture * focal * std::fabs(1.0 - kFocus / distance) /
                        (kFocus - focal) / 0.024 * height * 0.5;
  return std::min(radius, 0.025 * height);
}

struct Widths final {
  int focused = 0;
  int far = 0;
  int near = 0;
  double face = 0.0;
  double farRadius = 0.0;
  double nearRadius = 0.0;
};

bool measure(engine::EnginePipeline &pipeline, double white,
             Widths *out) noexcept {
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 8) ||
      !engine::tests::capture_presented_frame(pipeline, "dof.tga", &frame)) {
    return false;
  }
  int fx = 0;
  int fy = 0;
  project(frame, kFocused.x, kFocused.y, kFocused.distance, &fx, &fy);
  out->focused = edge_width(frame, kFocused, white);
  out->far = edge_width(frame, kFar, white);
  out->near = edge_width(frame, kNear, white);
  out->face = level_at(frame, fx, fy);
  out->farRadius = expected_radius(frame, kFar.distance);
  out->nearRadius = expected_radius(frame, kNear.distance);
  std::printf("dof_gpu_test: edges focused %d, far %d (radius %.1f), near %d "
              "(radius %.1f); focused face %.1f\n",
              out->focused, out->far, out->farRadius, out->near,
              out->nearRadius, out->face);
  return true;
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
  checked(engine::core::cvar_set_float("r_exposure", 1.0F), "r_exposure");

  Entity camera = kInvalidEntity;
  if (!author_scene(world, &camera)) {
    return 10;
  }
  Widths sharp{};
  if (!measure(pipeline, 230.0, &sharp)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  const double white = sharp.face;
  if ((white < 150.0) || (sharp.focused > kSharpEdge) ||
      (sharp.far > kSharpEdge) || (sharp.near > kSharpEdge)) {
    std::fprintf(stderr, "FAIL: without a profile the edges are not sharp\n");
    return 11;
  }
  engine::core::AssetRef profile{};
  static_cast<void>(engine::content::parse_asset_guid(kProfileGuid,
                                                      &profile.guid));
  world.get_camera_component_ptr(camera)->postProfileRef = profile;
  Widths blurred{};
  if (!measure(pipeline, white, &blurred)) {
    return 12;
  }
  if ((blurred.focused > kSharpEdge) ||
      (std::fabs(blurred.face - white) > 1.5)) {
    std::fprintf(stderr, "FAIL: what is in focus did not stay sharp\n");
    return 13;
  }
  // A disk of radius r spreads a step over about r to 1.6 r between its
  // tenth and nine-tenth levels; a blur unrelated to the lens's circle
  // falls outside this bracket.
  const bool farMatches = (blurred.far >= kMinSpread * blurred.farRadius) &&
                          (blurred.far <= kMaxSpread * blurred.farRadius);
  const bool nearMatches =
      (blurred.near >= kMinSpread * blurred.nearRadius) &&
      (blurred.near <= kMaxSpread * blurred.nearRadius);
  if (!farMatches || !nearMatches) {
    std::fprintf(stderr, "FAIL: what is out of focus did not blur by its "
                         "circle of confusion\n");
    return 14;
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
  const int result = engine::tests::run_gpu_scene_test("dof_gpu_test", &run);
  remove_project_files();
  return result;
}

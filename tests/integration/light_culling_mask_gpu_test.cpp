// Verifies on a real render device that a light's culling mask decides
// which meshes it lights, on the deferred and on the forward path alike
// (#1492).
//
// Two rough white cubes face the camera side by side: the left one on
// render layer 0, the right one on layer 1. A sun shines straight at
// their front faces with a mask of layer 0 alone, so it lights the left
// face and leaves the right one at the ambient term; widened to every
// layer it lights both alike. Then a point light in front of and between
// them, with a mask of layer 1 alone, lights the right face and not the
// left. Each case is read on the deferred path (the G-buffer's render
// layers against the sun's uniforms and the light table's rows) and on
// the forward path (each draw's light selection), and the two must agree.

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

constexpr const char *kMaterialPath = "assets/materials/culled_white.mat";
constexpr const char *kMaterialGuid = "5b0e2a8c-7f41-4d3b-9c6e-1a2f3b4c5d6e";

/// A face a light reaches is brighter than one it leaves out by more than
/// a quarter of the range a display shows; the faces it leaves out keep
/// only the 0.03 ambient term, a few code values.
constexpr double kMinLit = 64.0;
/// What two faces one light lights alike, or the two paths, may differ
/// by: the 8-bit G-buffer albedo against the forward path's float
/// uniform, about one code value, rounding in the tonemap, and the
/// face's lighting across the sampled block, which mirrors between the
/// two cubes.
constexpr double kTolerance = 4.0;
/// The cubes' centres sit this far either side of the view's axis, their
/// front faces this far in front of the camera.
constexpr float kCubeOffset = 1.2F;
constexpr float kFaceDepth = 3.5F;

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

/// The two front faces' levels.
struct Faces final {
  double left = -1.0;
  double right = -1.0;
};

/// The front faces in the next settled frame; negative levels when the
/// device returned no readback. Each face's centre is projected through
/// the camera's 60 degree vertical field of view.
Faces read_faces(engine::EnginePipeline &pipeline, const char *name) {
  CapturedFrame frame{};
  if (!engine::tests::settle_frames(pipeline, 20) ||
      !engine::tests::capture_presented_frame(pipeline, name, &frame)) {
    return {};
  }
  const double aspect =
      static_cast<double>(frame.width) / static_cast<double>(frame.height);
  const double halfWidth = kFaceDepth * std::tan(0.5235987755982988) * aspect;
  const double offset = 0.5 * (kCubeOffset / halfWidth) * frame.width;
  const int cy = static_cast<int>(frame.height / 2U);
  const double cx = 0.5 * frame.width;
  return {block_level(frame, static_cast<int>(cx - offset), cy, 4),
          block_level(frame, static_cast<int>(cx + offset), cy, 4)};
}

bool add_cube(World &world, float x, std::uint32_t layers) {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(x, 0.0F, -(kFaceDepth + 0.5F));
  const Entity cube = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  mesh.materialAssetId =
      engine::content::make_asset_id_from_path(kMaterialPath);
  mesh.layers = layers;
  mesh.castShadows = false;
  return (cube != kInvalidEntity) && world.add_mesh_component(cube, mesh);
}

/// The faces on the deferred, then the forward path.
struct BothPaths final {
  Faces deferred{};
  Faces forward{};
};

BothPaths read_both(engine::EnginePipeline &pipeline, const char *name) {
  using engine::tests::checked;
  BothPaths both{};
  checked(engine::core::cvar_set_bool("r_deferred", true), "r_deferred");
  both.deferred = read_faces(pipeline, name);
  checked(engine::core::cvar_set_bool("r_deferred", false), "r_deferred");
  both.forward = read_faces(pipeline, name);
  std::printf("%s: deferred left %.1f right %.1f, forward left %.1f right "
              "%.1f\n",
              name, both.deferred.left, both.deferred.right, both.forward.left,
              both.forward.right);
  return both;
}

/// Whether the two paths agree on both faces.
bool paths_agree(const BothPaths &both) noexcept {
  return (std::fabs(both.deferred.left - both.forward.left) <= kTolerance) &&
         (std::fabs(both.deferred.right - both.forward.right) <= kTolerance);
}

/// Checks one case: the face `lit` names is brighter than the other by at
/// least kMinLit on both paths, or with `lit` null the two faces match.
int check_case(const BothPaths &both, const char *lit, int code) noexcept {
  if ((both.deferred.left < 0.0) || (both.forward.left < 0.0)) {
    return code;
  }
  for (const Faces *faces : {&both.deferred, &both.forward}) {
    const double leftOver = faces->left - faces->right;
    const bool ok =
        (lit == nullptr)
            ? (std::fabs(leftOver) <= kTolerance) && (faces->left >= kMinLit)
            : ((std::string(lit) == "left") ? leftOver : -leftOver) >= kMinLit;
    if (!ok) {
      std::fprintf(stderr, "FAIL: case %d lights the wrong faces\n", code);
      return code + 1;
    }
  }
  if (!paths_agree(both)) {
    std::fprintf(stderr, "FAIL: case %d differs between the paths\n", code);
    return code + 2;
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

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  set_quiet_post();
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = engine::math::Vec3(0.0F, 0.0F, -1.0F);
  light.intensity = 2.0F;
  light.cullingMask = 0x1U;
  if (!add_cube(world, -kCubeOffset, 0x1U) ||
      !add_cube(world, kCubeOffset, 0x2U) || (sun == kInvalidEntity) ||
      !world.add_light_component(sun, light) ||
      !engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 0.0F),
                                engine::math::Vec3(0.0F, 0.0F, -1.0F))) {
    return 10;
  }
  const BothPaths sunLeft = read_both(pipeline, "culled_sun_left.tga");
  if (sunLeft.deferred.left < 0.0) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  if (const int result = check_case(sunLeft, "left", 20); result != 0) {
    return result;
  }
  light.cullingMask = 0xFFFFFFFFU;
  if (!world.remove_light_component(sun) ||
      !world.add_light_component(sun, light)) {
    return 11;
  }
  if (const int result =
          check_case(read_both(pipeline, "culled_sun_all.tga"), nullptr, 30);
      result != 0) {
    return result;
  }

  if (!world.remove_light_component(sun)) {
    return 12;
  }
  engine::runtime::Transform at{};
  at.position = engine::math::Vec3(0.0F, 0.0F, -2.0F);
  const Entity lamp = world.create_scene_object(at);
  engine::runtime::PointLightComponent point{};
  point.intensity = 6.0F;
  point.radius = 6.0F;
  point.cullingMask = 0x2U;
  if ((lamp == kInvalidEntity) ||
      !world.add_point_light_component(lamp, point)) {
    return 13;
  }
  if (const int result = check_case(
          read_both(pipeline, "culled_point_right.tga"), "right", 40);
      result != 0) {
    return result;
  }
  point.cullingMask = 0xFFFFFFFFU;
  if (!world.remove_point_light_component(lamp) ||
      !world.add_point_light_component(lamp, point)) {
    return 14;
  }
  return check_case(read_both(pipeline, "culled_point_all.tga"), nullptr, 50);
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_project_files()) {
    std::fprintf(stderr, "FAIL: could not write the test material\n");
    remove_project_files();
    return 1;
  }
  const int result =
      engine::tests::run_gpu_scene_test("light_culling_mask_gpu_test", &run);
  remove_project_files();
  return result;
}

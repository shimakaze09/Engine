// Golden-image renderer test (#820): renders a small set of deterministic
// scenes through the production pipeline and holds each frame against a
// stored reference, so a shader, state or pass-order change that shifts
// what a frame shows fails CI even when every region predicate of the
// other gpu suites still holds.
//
// Scenes:
// - shading_models: a physically based, a toon and an unlit sphere lit
//   from the right; the toon bands, the PBR falloff and the tonemap.
// - shadow: a cube on a floor under a low sun; the cascades and the
//   shadow multiply.
// - sky: a floor running to the horizon under the default environment,
//   with the scene's Fog at its defaults; the sky, the fog and the far
//   field.
// - toon_character: the sample's rigged character in the toon material,
//   held in a pose of its idle animation, on a floor under a sun; the
//   skinning palette, the toon bands on a skinned mesh and its shadow.
//
// The references are frames of software rasterizers, reduced to 160 x 90;
// none is a hardware observation. shading_models, shadow and sky are Mesa
// lavapipe's on Vulkan, the CI lane's (recorded on Ubuntu 24.04's Mesa
// 25.2.8). toon_character is Microsoft WARP's on Direct3D 11, which draws the
// other three within 0.2 of a level of lavapipe on average and within 7
// levels of luma at every pixel. Only a frame of lavapipe's is compared: the
// test reports a stated skip on any other device. ENGINE_UPDATE_GOLDENS=1 (or
// --update-goldens) rewrites the references instead of comparing; the verify
// skill says when that is allowed. A failed comparison writes the reduced
// frame and an amplified difference image under ENGINE_GOLDEN_OUT, which CI
// uploads.

#include "../golden_image.h"
#include "../gpu_scene_fixture.h"

#include "engine/core/platform.h"
#include "engine/engine_config.h"

#include <cstdio>
#include <cstring>
#include <string>

#ifndef ENGINE_GOLDEN_DIR
#error "ENGINE_GOLDEN_DIR names the folder holding the reference frames"
#endif
#ifndef ENGINE_GOLDEN_OUT
#error "ENGINE_GOLDEN_OUT names the folder a failed comparison writes to"
#endif

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;
using engine::tests::GoldenDifference;
using engine::tests::GoldenImage;

/// The reduced size: an 8 x 8 block of the CI lane's 1280 x 720 frame
/// per pixel, which averages away a rasterizer's last-bit rounding while
/// a shadow, a toon band or a sphere's edge still spans many pixels.
constexpr std::uint32_t kGoldenWidth = 160U;
constexpr std::uint32_t kGoldenHeight = 90U;

// Tolerances, in 8-bit levels of the reduced frame. Two runs on one Mesa
// build reduce to identical frames (0.000 mean, 0 changed pixels), so
// these are headroom for a Mesa update's rounding, not for noise. The
// breaks they must catch are far outside them, as measured: with the
// tonemap bypassed every scene's mean moves by about 21 levels and some
// 10,000 pixels change; with the sun's shadow multiply removed the shadow
// scene has 128 pixels changed by up to 160 levels of luma.
/// The mean absolute difference over every pixel and channel.
constexpr double kMeanChannelTolerance = 1.0;
/// A pixel whose luma differs by more than this counts as changed.
constexpr double kLumaTolerance = 12.0;
/// Changed pixels allowed: a stray edge pixel or two along a silhouette.
constexpr std::uint32_t kChangedPixelsAllowed = 4U;
/// The difference image's gain, so a few levels show.
constexpr int kDifferenceGain = 8;

bool g_update = false;

using SceneAuthor = bool (*)(World &world);

struct GoldenScene final {
  const char *name;
  SceneAuthor author;
};

Entity add_sphere(World &world, float height, const char *material) noexcept {
  engine::runtime::Transform transform{};
  transform.position = engine::math::Vec3(0.0F, height, -4.0F);
  const Entity sphere = world.create_scene_object(transform);
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId =
      engine::content::make_asset_id_from_path("builtin://sphere");
  mesh.materialAssetId = engine::content::make_asset_id_from_path(material);
  return ((sphere != kInvalidEntity) && world.add_mesh_component(sphere, mesh))
             ? sphere
             : kInvalidEntity;
}

/// Three spheres in a column, the sample's pbr, toon and unlit materials,
/// lit level from the right so none shades another.
bool author_shading_models(World &world) noexcept {
  const char *const materials[] = {"assets/materials/pbr_example.mat",
                                   "assets/materials/toon_example.mat",
                                   "assets/materials/unlit_example.mat"};
  for (int i = 0; i < 3; ++i) {
    if (add_sphere(world, 1.2F * static_cast<float>(1 - i), materials[i]) ==
        kInvalidEntity) {
      return false;
    }
  }
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = engine::math::Vec3(-1.0F, 0.0F, 0.0F);
  light.intensity = 2.0F;
  return (sun != kInvalidEntity) && world.add_light_component(sun, light) &&
         engine::tests::look_from(world, engine::math::Vec3(0.0F, 0.0F, 0.0F),
                                  engine::math::Vec3(0.0F, 0.0F, -1.0F));
}

/// A two-metre cube on a floor, its shadow thrown across the middle of
/// the view by a low sun along +x, seen from above and in front.
bool author_shadow(World &world) noexcept {
  engine::runtime::Transform cube{};
  cube.position = engine::math::Vec3(-3.0F, 1.0F, 0.0F);
  cube.scale = engine::math::Vec3(2.0F, 2.0F, 2.0F);
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = engine::math::Vec3(1.0F, -0.6F, 0.0F);
  light.intensity = 3.0F;
  return (engine::tests::add_builtin_mesh(
              world, "builtin://plane",
              engine::tests::framed_floor_transform(60.0F),
              engine::math::Vec3(0.8F, 0.8F, 0.8F)) != kInvalidEntity) &&
         (engine::tests::add_builtin_mesh(
              world, "builtin://cube", cube,
              engine::math::Vec3(0.8F, 0.8F, 0.8F)) != kInvalidEntity) &&
         (sun != kInvalidEntity) && world.add_light_component(sun, light) &&
         engine::tests::look_from(world, engine::math::Vec3(0.0F, 6.0F, 10.0F),
                                  engine::math::Vec3(0.0F, 0.0F, 0.0F));
}

/// A wide floor running to the horizon under the default environment, a
/// raised sun and a Fog at its defaults, the camera low and looking out
/// level, so the upper half of the frame is sky and the lower half fogged
/// ground.
bool author_sky(World &world) noexcept {
  const Entity fog = world.create_entity();
  if ((fog == kInvalidEntity) ||
      !world.add_fog(fog, engine::runtime::FogComponent{})) {
    return false;
  }
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = engine::math::Vec3(0.3F, -0.5F, -0.8F);
  light.intensity = 3.0F;
  return (engine::tests::add_builtin_mesh(
              world, "builtin://plane",
              engine::tests::framed_floor_transform(180.0F),
              engine::math::Vec3(0.5F, 0.6F, 0.4F)) != kInvalidEntity) &&
         (sun != kInvalidEntity) && world.add_light_component(sun, light) &&
         engine::tests::look_from(world, engine::math::Vec3(0.0F, 2.0F, 0.0F),
                                  engine::math::Vec3(0.0F, 2.0F, -10.0F));
}

/// The sample's rigged character in the toon material, its idle
/// animation held still at kPoseSeconds so every frame shows one pose, on
/// a floor under a sun from the right, so each side of the body falls in
/// another toon band, seen from the front at chest height.
bool author_toon_character(World &world) noexcept {
  // Into the idle clip, so the pose is not the bind pose.
  constexpr float kPoseSeconds = 0.4F;
  const char *mount = engine::active_config().assetMount;
  char meshPath[256] = {};
  std::snprintf(meshPath, sizeof(meshPath), "%s/character.mesh", mount);
  const Entity character = world.create_scene_object();
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path(meshPath);
  mesh.materialAssetId = engine::content::make_asset_id_from_path(
      "assets/materials/toon_example.mat");
  engine::runtime::AnimationComponent animation{};
  std::snprintf(animation.controllerPath, sizeof(animation.controllerPath),
                "%s/character.animctrl", mount);
  animation.playbackSpeed = 0.0F;
  animation.stateTime = kPoseSeconds;
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = engine::math::Vec3(-0.8F, -0.5F, -0.3F);
  light.intensity = 3.0F;
  return (character != kInvalidEntity) &&
         world.add_mesh_component(character, mesh) &&
         world.add_animation_component(character, animation) &&
         (engine::tests::add_builtin_mesh(
              world, "builtin://plane",
              engine::tests::framed_floor_transform(20.0F),
              engine::math::Vec3(0.8F, 0.8F, 0.8F)) != kInvalidEntity) &&
         (sun != kInvalidEntity) && world.add_light_component(sun, light) &&
         engine::tests::look_from(world, engine::math::Vec3(0.6F, 1.1F, 2.0F),
                                  engine::math::Vec3(0.0F, 0.8F, 0.0F));
}

constexpr GoldenScene kScenes[] = {
    {"shading_models", &author_shading_models},
    {"shadow", &author_shadow},
    {"sky", &author_sky},
    {"toon_character", &author_toon_character},
};

/// Why this device's frames are not compared, or null when they are: only
/// Mesa lavapipe's on Vulkan are.
const char *unsupported_device() noexcept {
#if !defined(__linux__)
  return "only frames of lavapipe, a Linux rasterizer, are compared";
#else
  char icd[4096] = {};
  if (!engine::core::non_empty_env("VK_ICD_FILENAMES", icd, sizeof(icd)) ||
      (std::strstr(icd, "lvp_icd") == nullptr)) {
    return "VK_ICD_FILENAMES does not name Mesa lavapipe (lvp_icd), the "
           "rasterizer whose frames are compared";
  }
  const char *renderer =
      engine::core::cvar_get_string("r_bgfx_renderer", "auto");
  if ((std::strcmp(renderer, "auto") != 0) &&
      (std::strcmp(renderer, "vulkan") != 0)) {
    return "r_bgfx_renderer names another API than Vulkan";
  }
  return nullptr;
#endif
}

std::string reference_path(const char *scene) {
  return std::string(ENGINE_GOLDEN_DIR) + "/" + scene + ".png";
}

std::string output_path(const char *scene, const char *suffix) {
  return std::string(ENGINE_GOLDEN_OUT) + "/" + scene + suffix;
}

/// Renders `scene` from a fresh World and reduces the presented frame.
/// False when the scene, a frame or the readback fails.
bool render_scene(engine::EnginePipeline &pipeline, World &world,
                  const GoldenScene &scene, GoldenImage *out) {
  engine::runtime::reset_world(world);
  if (!scene.author(world)) {
    std::fprintf(stderr, "FAIL: %s: the scene was refused\n", scene.name);
    return false;
  }
  CapturedFrame frame{};
  const std::string capture = std::string("golden_") + scene.name + ".tga";
  // Twelve frames: the cascades, the BRDF table and every history the
  // post stack keeps have settled long before.
  if (!engine::tests::settle_frames(pipeline, 12) ||
      !engine::tests::capture_presented_frame(pipeline, capture.c_str(),
                                              &frame) ||
      !engine::tests::reduce_frame(frame, kGoldenWidth, kGoldenHeight, out)) {
    std::fprintf(stderr, "FAIL: %s: no frame to compare\n", scene.name);
    return false;
  }
  return true;
}

/// Holds one reduced frame against its reference; 0 when it matches.
int compare_scene(const GoldenScene &scene, const GoldenImage &actual) {
  GoldenImage expected{};
  if (!engine::tests::load_golden_png(reference_path(scene.name).c_str(),
                                      &expected)) {
    std::fprintf(stderr,
                 "FAIL: %s: no reference at %s; run with "
                 "ENGINE_UPDATE_GOLDENS=1 to record one\n",
                 scene.name, reference_path(scene.name).c_str());
    return 1;
  }
  GoldenDifference difference{};
  if (!engine::tests::compare_golden(actual, expected, kLumaTolerance,
                                     &difference)) {
    std::fprintf(stderr, "FAIL: %s: the reference is %ux%u, not %ux%u\n",
                 scene.name, expected.width, expected.height, actual.width,
                 actual.height);
    return 2;
  }
  std::printf("golden_frames_gpu_test: %s: mean %.3f levels, worst luma "
              "%.2f at (%u, %u), %u pixel(s) over %.0f\n",
              scene.name, difference.meanChannel, difference.maxLuma,
              difference.worstX, difference.worstY, difference.pixelsOver,
              kLumaTolerance);
  if ((difference.meanChannel <= kMeanChannelTolerance) &&
      (difference.pixelsOver <= kChangedPixelsAllowed)) {
    return 0;
  }
  std::fprintf(stderr,
               "FAIL: %s differs from its reference; the frame and the "
               "difference are in %s\n",
               scene.name, ENGINE_GOLDEN_OUT);
  static_cast<void>(engine::tests::write_golden_png(
      output_path(scene.name, "_actual.png").c_str(), actual));
  static_cast<void>(engine::tests::write_golden_png(
      output_path(scene.name, "_difference.png").c_str(),
      engine::tests::golden_difference_image(actual, expected,
                                             kDifferenceGain)));
  return 3;
}

int run(engine::EnginePipeline &pipeline, World &world) {
  const char *why = unsupported_device();
  if (why != nullptr) {
    std::printf("SKIPPED: %s\n", why);
    return 0;
  }
  int failures = 0;
  for (const GoldenScene &scene : kScenes) {
    GoldenImage actual{};
    if (!render_scene(pipeline, world, scene, &actual)) {
      ++failures;
      continue;
    }
    if (g_update) {
      const bool written = engine::tests::write_golden_png(
          reference_path(scene.name).c_str(), actual);
      std::printf("golden_frames_gpu_test: %s: reference %s\n", scene.name,
                  written ? "recorded" : "NOT recorded");
      failures += written ? 0 : 1;
      continue;
    }
    failures += (compare_scene(scene, actual) != 0) ? 1 : 0;
  }
  return (failures == 0) ? 0 : 10;
}

int run_body(engine::EnginePipeline &pipeline, World &world) noexcept {
  return run(pipeline, world);
}

} // namespace

int main(int argc, char **argv) {
  char update[8] = {};
  g_update = engine::core::non_empty_env("ENGINE_UPDATE_GOLDENS", update,
                                         sizeof(update)) &&
             (std::strcmp(update, "1") == 0);
  for (int i = 1; i < argc; ++i) {
    g_update = g_update || (std::strcmp(argv[i], "--update-goldens") == 0);
  }
  return engine::tests::run_gpu_scene_test("golden_frames_gpu_test", &run_body);
}

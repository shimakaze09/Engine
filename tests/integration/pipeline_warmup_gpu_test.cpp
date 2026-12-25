// Verifies on the real render device that nothing in a scene is the first of
// its kind to be drawn when the camera turns to it (pipeline_warmup.cpp).
//
// One of each kind of draw stands behind the camera: the three shading
// models, a pair that draws as one instanced batch, plain and mirrored, a
// see-through cube, a cut-out, a posed character in two materials, swaying
// foliage, a scattered mesh and a cube on the camera's overlay layer; a sun, a
// spot and a point light cast shadows, the last two far from everything. The
// engine draws that twice. With r_pipeline_warmup off, turning round, bringing
// the two lights over and placing a decal and a mirrored one makes the
// pipelines all these draw with, on the frames they first show; with it on
// that makes none, and neither does moving every object, which the velocity
// pass then draws. A backend that does not say how many pipelines it made is a
// stated skip.

#include "../environment.h"
#include "../gpu_frame_capture.h"
#include "../gpu_scene_fixture.h"
#include "../png_fixture.h"
#include "../user_data_folder.h"
#include "engine/content/asset_metadata.h"
#include "engine/core/console.h"
#include "engine/core/cvar.h"
#include "engine/engine_config.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/renderer_frame_stats.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::MeshComponent;
using engine::runtime::Transform;
using engine::runtime::World;

constexpr const char *kMaskPath = "assets/textures/pipeline_warmup_mask.png";
constexpr const char *kMaskGuid = "5b0a6d1e-93c4-4f27-8a5d-1c7e60b2f938";
constexpr const char *kCutOutPath = "assets/materials/pipeline_warmup_cut.mat";
constexpr const char *kCutOutGuid = "e2f41c87-0d6b-4b9a-9c35-7a84d1f50b6e";

/// The render layer the overlay cube is on and the camera overlays.
constexpr std::uint32_t kOverlayLayer = 0x8U;

/// How far behind the camera the row of objects stands, and where the spot
/// and the point light wait, out of reach of all of them.
constexpr float kRowZ = 9.0F;
constexpr float kLightsAwayZ = -60.0F;

/// What one run of the engine did; `drawn` stays false when this machine's
/// device cannot say, which the run then printed.
struct Run final {
  bool drawn = false;
  /// Pipelines made since the start: while the camera looked away, once it
  /// had turned round, and once everything had moved.
  std::uint32_t away = 0U;
  std::uint32_t turned = 0U;
  std::uint32_t moved = 0U;
  /// Whether the turned view shows anything.
  bool shows = false;
};
Run g_run{};

/// The entities the test moves after the scene has settled.
struct Scene final {
  Entity camera = kInvalidEntity;
  Entity spot = kInvalidEntity;
  Entity point = kInvalidEntity;
  std::vector<Entity> objects;
};

bool write_file(const std::string &path, const void *bytes, std::size_t size) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file.write(static_cast<const char *>(bytes),
             static_cast<std::streamsize>(size));
  file.close();
  return !file.fail();
}

bool write_text(const std::string &path, const std::string &text) {
  return write_file(path, text.data(), text.size());
}

std::string meta(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

/// The cut-out material and its mask, one opaque texel and three holes.
bool write_cut_out() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/textures", ec);
  std::filesystem::create_directories("assets/materials", ec);
  const std::vector<unsigned char> mask = engine::tests::encode_rgb8_png(
      2U, 2U, {255U, 255U, 255U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U});
  return !ec && write_file(kMaskPath, mask.data(), mask.size()) &&
         write_text(std::string(kMaskPath) + ".meta", meta(kMaskGuid)) &&
         write_text(std::string(kCutOutPath) + ".meta", meta(kCutOutGuid)) &&
         write_text(kCutOutPath, std::string("{\"version\":4,\"alphaMode\":"
                                             "\"mask\",\"alphaCutoff\":0.5,"
                                             "\"textures\":{\"opacity\":\"") +
                                     kMaskGuid + "\"}}");
}

void remove_cut_out() {
  std::error_code ec{};
  for (const char *path : {kMaskPath, kCutOutPath}) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

/// Adds an object drawing `mesh` at `x` along the row behind the camera, or
/// its mirror image above the row when `mirrored`.
Entity add_object(World &world, Scene &scene, float x,
                  const MeshComponent &mesh, bool mirrored = false) {
  Transform transform{};
  transform.position = Vec3(x, mirrored ? 3.0F : 0.0F, kRowZ);
  transform.scale.x = mirrored ? -1.0F : 1.0F;
  const Entity entity = world.create_scene_object(transform);
  if ((entity == kInvalidEntity) || !world.add_mesh_component(entity, mesh)) {
    return kInvalidEntity;
  }
  scene.objects.push_back(entity);
  return entity;
}

/// A mesh by its path, in a material by its path or, with none, in the
/// component's own colour.
MeshComponent mesh_of(const char *path, const char *material) noexcept {
  MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path(path);
  mesh.materialAssetId =
      (material != nullptr) ? engine::content::make_asset_id_from_path(material)
                            : 0ULL;
  return mesh;
}

/// The sample's rigged character walking on the spot, in `material`.
bool add_character(World &world, Scene &scene, float x, const char *material) {
  const char *mount = engine::active_config().assetMount;
  char path[256] = {};
  std::snprintf(path, sizeof(path), "%s/character.mesh", mount);
  const Entity character = add_object(world, scene, x, mesh_of(path, material));
  engine::runtime::AnimationComponent animation{};
  std::snprintf(animation.controllerPath, sizeof(animation.controllerPath),
                "%s/character.animctrl", mount);
  return (character != kInvalidEntity) &&
         world.add_animation_component(character, animation);
}

/// One object of each kind of draw a mesh component can give.
bool add_meshes(World &world, Scene &scene) {
  MeshComponent glass = mesh_of("builtin://cube", nullptr);
  glass.opacity = 0.4F;
  MeshComponent overlay =
      mesh_of("builtin://cube", "assets/materials/unlit_example.mat");
  overlay.layers = kOverlayLayer;
  const MeshComponent meshes[] = {
      mesh_of("builtin://sphere", "assets/materials/pbr_example.mat"),
      mesh_of("builtin://sphere", "assets/materials/toon_example.mat"),
      mesh_of("builtin://sphere", "assets/materials/unlit_example.mat"),
      mesh_of("builtin://cube", nullptr),
      mesh_of("builtin://cube", nullptr),
      glass,
      mesh_of("builtin://cube", kCutOutPath),
      overlay};
  float x = -7.0F;
  for (const MeshComponent &mesh : meshes) {
    if (add_object(world, scene, x, mesh) == kInvalidEntity) {
      return false;
    }
    x += 1.5F;
  }
  const MeshComponent cube = mesh_of("builtin://cube", nullptr);
  if ((add_object(world, scene, -1.0F, cube, true) == kInvalidEntity) ||
      (add_object(world, scene, 1.0F, cube, true) == kInvalidEntity)) {
    return false;
  }
  return add_character(world, scene, 5.0F, nullptr) &&
         add_character(world, scene, 6.5F, "assets/materials/toon_example.mat");
}

/// A swaying foliage patch and a scattered mesh over the row.
bool add_vegetation(World &world) noexcept {
  Transform transform{};
  transform.position = Vec3(0.0F, 2.0F, kRowZ + 2.0F);
  const Entity patch = world.create_scene_object(transform);
  engine::runtime::FoliagePatchComponent foliage{};
  foliage.meshAssetIds[0] =
      engine::content::make_asset_id_from_path("builtin://sphere");
  foliage.instanceCount = 3U;
  for (std::uint32_t i = 0U; i < foliage.instanceCount; ++i) {
    foliage.instances[i].offset =
        Vec3(static_cast<float>(i) - 1.0F, 0.0F, 0.0F);
    foliage.instances[i].scale = 0.4F;
  }
  transform.position = Vec3(0.0F, -1.5F, kRowZ + 2.0F);
  const Entity field = world.create_scene_object(transform);
  engine::runtime::MeshScatterComponent scatter{};
  scatter.meshAssetId =
      engine::content::make_asset_id_from_path("builtin://cube");
  scatter.count = 32U;
  scatter.minScale = 0.2F;
  scatter.maxScale = 0.4F;
  return (patch != kInvalidEntity) &&
         world.add_foliage_patch_component(patch, foliage) &&
         (field != kInvalidEntity) && world.add_mesh_scatter(field, scatter);
}

/// A decal around the row and, beside it, a mirrored one.
bool add_decals(World &world) noexcept {
  engine::runtime::DecalComponent decal{};
  decal.materialAssetId = engine::content::make_asset_id_from_path(
      "assets/materials/pbr_example.mat");
  for (const float side : {1.0F, -1.0F}) {
    Transform transform{};
    transform.position = Vec3(4.0F * side, 0.0F, kRowZ);
    transform.scale.x = side;
    const Entity entity = world.create_scene_object(transform);
    if ((entity == kInvalidEntity) || !world.add_decal(entity, decal)) {
      return false;
    }
  }
  return true;
}

/// The sun, and a spot and a point light that cast shadows where nothing is
/// in their reach.
bool add_lights(World &world, Scene &scene) noexcept {
  engine::runtime::LightComponent sun{};
  sun.direction = Vec3(0.1F, -1.0F, 0.2F);
  engine::runtime::SpotLightComponent spot{};
  spot.radius = 12.0F;
  spot.outerConeAngle = 1.2F;
  spot.castShadow = true;
  engine::runtime::PointLightComponent point{};
  point.radius = 12.0F;
  point.castShadow = true;
  Transform away{};
  away.position = Vec3(0.0F, 3.0F, kLightsAwayZ);
  const Entity sky = world.create_scene_object();
  scene.spot = world.create_scene_object(away);
  scene.point = world.create_scene_object(away);
  return (sky != kInvalidEntity) && world.add_light_component(sky, sun) &&
         (scene.spot != kInvalidEntity) &&
         world.add_spot_light_component(scene.spot, spot) &&
         (scene.point != kInvalidEntity) &&
         world.add_point_light_component(scene.point, point);
}

/// Where the camera stands, looking along -z, or along +z once it has
/// `turned` round to the row.
Transform camera_pose(bool turned) noexcept {
  Transform transform{};
  transform.position = Vec3(0.0F, 1.0F, 0.0F);
  static_cast<void>(
      engine::math::look_rotation(Vec3(0.0F, 0.0F, turned ? 1.0F : -1.0F),
                                  Vec3(0.0F, 1.0F, 0.0F), &transform.rotation));
  return transform;
}

bool add_camera(World &world, Scene &scene) noexcept {
  engine::runtime::CameraComponent camera{};
  camera.blendSpeed = 1000.0F;
  camera.farPlane = 200.0F;
  camera.priority = 10.0F;
  camera.overlayMask = kOverlayLayer;
  scene.camera = world.create_scene_object(camera_pose(false));
  return (scene.camera != kInvalidEntity) &&
         world.add_camera_component(scene.camera, camera);
}

/// The pipelines made since the device started, whoever compiled them.
std::uint32_t pipelines_made() noexcept {
  const engine::renderer::RendererFrameStats stats =
      engine::renderer::renderer_get_last_frame_stats();
  return stats.pipelinesCompiled + stats.pipelinesReused;
}

/// Draws frames until the console's pipeline_warmup says that everything in
/// the scene has its pipelines, which it never does with the warm-up off.
bool draw_until_readied(engine::EnginePipeline &pipeline) noexcept {
  const bool on = engine::core::cvar_get_bool("r_pipeline_warmup", false);
  for (int frame = 0; frame < 120; ++frame) {
    engine::core::ConsoleResult said{};
    if (!engine::core::console_execute("pipeline_warmup", &said) || !said.ok) {
      return false;
    }
    if (said.boolean) {
      return on;
    }
    if (!pipeline.execute_frame()) {
      return false;
    }
  }
  return !on;
}

/// Turns the camera to the row, brings the two lights over it and places the
/// decals, which a view draws wherever it looks.
bool turn_round(World &world, const Scene &scene) noexcept {
  Transform over{};
  over.position = Vec3(0.0F, 4.0F, kRowZ);
  return world.add_transform(scene.camera, camera_pose(true)) &&
         world.add_transform(scene.spot, over) &&
         world.add_transform(scene.point, over) && add_decals(world);
}

/// Lifts every object a little on each of a few frames, so the velocity pass
/// draws all of them.
bool move_objects(engine::EnginePipeline &pipeline, World &world,
                  const Scene &scene) noexcept {
  for (int frame = 0; frame < 4; ++frame) {
    for (const Entity entity : scene.objects) {
      Transform transform{};
      if (!world.get_transform(entity, &transform)) {
        return false;
      }
      transform.position.y += 0.05F;
      if (!world.add_transform(entity, transform)) {
        return false;
      }
    }
    if (!pipeline.execute_frame()) {
      return false;
    }
  }
  return true;
}

/// Whether anything is to be seen: some pixel is far from the first one.
bool shows_something(const engine::tests::CapturedFrame &picture) noexcept {
  for (std::uint32_t y = 0U; y < picture.height; ++y) {
    for (std::uint32_t x = 0U; x < picture.width; ++x) {
      const int difference = static_cast<int>(picture.channel(x, y, 1U)) -
                             static_cast<int>(picture.channel(0U, 0U, 1U));
      if ((difference > 32) || (difference < -32)) {
        return true;
      }
    }
  }
  return false;
}

/// Looks away from the scene, turns to it and moves it, leaving in g_run the
/// pipelines each took.
int look_around(engine::EnginePipeline &pipeline, World &world) noexcept {
  const char *backend = engine::renderer::render_device()->name;
  if ((std::strcmp(backend, "bgfx/Vulkan") != 0) &&
      (std::strcmp(backend, "bgfx/Direct3D 12") != 0)) {
    std::printf("SKIPPED: the %s backend does not count its pipelines\n",
                backend);
    return 0;
  }
  // Temporal AA is what reads the velocity of what moves.
  engine::tests::checked(engine::core::cvar_set_bool("r_taa", true), "r_taa");
  Scene scene{};
  if (!add_camera(world, scene) || !add_lights(world, scene) ||
      !add_meshes(world, scene) || !add_vegetation(world)) {
    std::fprintf(stderr, "FAIL: the scene was not built\n");
    return 10;
  }
  // The character's mesh loads over some frames.
  if (!engine::tests::settle_frames(pipeline, 60) ||
      !draw_until_readied(pipeline)) {
    std::fprintf(stderr, "FAIL: pipeline_warmup says the scene is ready while "
                         "the warm-up is on, and only then\n");
    return 11;
  }
  g_run.away = pipelines_made();
  engine::tests::CapturedFrame picture{};
  if (!turn_round(world, scene) || !engine::tests::settle_frames(pipeline, 6) ||
      !engine::tests::capture_presented_frame(
          pipeline, "pipeline_warmup_gpu.tga", &picture)) {
    std::fprintf(stderr, "FAIL: the turned view was not drawn\n");
    return 12;
  }
  g_run.turned = pipelines_made();
  g_run.shows = shows_something(picture);
  if (!move_objects(pipeline, world, scene)) {
    return 13;
  }
  g_run.moved = pipelines_made();
  g_run.drawn = true;
  return 0;
}

/// Starts the engine with r_pipeline_warmup `on` or off, looks around and
/// shuts it down. The fixture's or look_around's exit code, 0 for a run that
/// drew or was skipped.
int run_engine(bool on, Run *out) {
  if (!engine::tests::set_environment("ENGINE_CVAR_r_pipeline_warmup",
                                      on ? "1" : "0")) {
    return 14;
  }
  g_run = Run{};
  const int result = engine::tests::run_gpu_scene_test(
      "pipeline_warmup_gpu_test", &look_around);
  *out = g_run;
  std::printf("r_pipeline_warmup %s: %u pipelines looking away, %u more on "
              "turning round, %u more on moving\n",
              on ? "on" : "off", out->away, out->turned - out->away,
              out->moved - out->turned);
  return result;
}

int check_runs() {
  Run off{};
  int result = run_engine(false, &off);
  if ((result != 0) || !off.drawn) {
    return result;
  }
  // The control: without the warm-up the scene does need pipelines of its
  // own on the frame it comes into view, one for each of its eleven kinds and
  // each decal, and more.
  if (!off.shows || ((off.turned - off.away) < 13U)) {
    std::fprintf(stderr, "FAIL: the turned view shows the scene, drawn with "
                         "pipelines the first view had no use for\n");
    return 15;
  }
  Run on{};
  result = run_engine(true, &on);
  if (result != 0) {
    return result;
  }
  if (!on.shows || (on.turned != on.away) || (on.moved != on.turned)) {
    std::fprintf(stderr,
                 "FAIL: %u pipelines were made on turning to the "
                 "scene and %u on moving it, not 0 and 0\n",
                 on.turned - on.away, on.moved - on.turned);
    return 16;
  }
  return 0;
}

} // namespace

int main() {
  engine::tests::UserDataFolder user;
  if (!user.use_empty("pipeline_warmup_gpu_user")) {
    std::fprintf(stderr, "FAIL: no per-user folder of the test's own\n");
    return 9;
  }
  if (!engine::tests::enter_asset_root() || !write_cut_out()) {
    std::fprintf(stderr, "FAIL: could not write the test's assets\n");
    remove_cut_out();
    return 1;
  }
  const int result = check_runs();
  remove_cut_out();
  return result;
}

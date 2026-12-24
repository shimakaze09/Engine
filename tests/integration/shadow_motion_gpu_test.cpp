// Verifies on the real render device that a shadow has the shape of what casts
// it while the wind or an animation moves that (#1674, #1676, #1678).
//
// The posts of a foliage patch bend in the wind. Two characters walk out of
// step, one of them in a material with an alpha mask. A sun, a spot light and
// a point light each light both scenes, and a wall behind the casters takes
// their shadows.
//
// A light's shadow falls on what stands behind the casters as the light sees
// them. So one picture is taken from the light's own place, and tells in which
// directions a caster stands. A second camera, between the casters and the
// wall, then looks at the wall with the light's shadows and without, and a
// place of the wall has to be dark exactly where the first picture shows a
// caster in its direction.
//
// The casters stand still until their shadow maps are drawn, and the motion
// has to take them clearly away from there: a shadow left behind would not
// show otherwise. The pictures are taken with the clock stopped. While a lamp
// is on, a sun shines on the wall's back, whose shadow maps are drawn before
// the lamp's and hold the same casters.

#include "../gpu_frame_points.h"
#include "../gpu_scene_fixture.h"
#include "../lit_ball.h"
#include "../png_fixture.h"

#include "engine/engine_config.h"
#include "engine/math/quat.h"
#include "engine/math/scalar.h"
#include "engine/math/vec3.h"
#include "engine/renderer/camera.h"
#include "engine/runtime/animation_system.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::Transform;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kMaskPath = "assets/textures/shadow_motion_mask.png";
constexpr const char *kMaskGuid = "0f7c1b52-6d3e-4a88-9b41-7e25d0c9a613";
constexpr const char *kMaskedPath = "assets/materials/shadow_motion_masked.mat";
constexpr const char *kMaskedGuid = "b83d4e06-21fa-4c5d-8e97-3a60f1d27c45";

enum class Kind { Sun, Spot, Point };

struct Light final {
  Kind kind;
  const char *name;
  const char *shadows; // the console variable that turns its shadows on
};
constexpr std::array<Light, 3> kLights = {{
    {Kind::Sun, "sun", "r_shadows"},
    {Kind::Spot, "spot light", "r_spot_shadows"},
    {Kind::Point, "point light", "r_point_shadows"},
}};

/// The casters stand on both sides of kMiddle, the light kAway metres before
/// it, and the wall behind.
constexpr Vec3 kMiddle(0.0F, 0.9F, 0.0F);
constexpr float kAway = 3.0F;
constexpr float kWallZ = -3.0F;
constexpr Vec3 kCasterColour(0.9F, 0.04F, 0.04F);

/// Seconds of the wind's and the animations' clock to a frame.
constexpr double kFrameSeconds = 0.04;

/// One light on one group of casters, as far as the test has built it.
struct Stage final {
  engine::EnginePipeline &pipeline;
  World &world;
  Light light;
  Entity camera = kInvalidEntity;
  std::array<Entity, 2> casters = {kInvalidEntity, kInvalidEntity};
};

/// Which way the light shines.
Vec3 shine() noexcept {
  return engine::math::normalize(Vec3(0.1F, -0.1F, -1.0F));
}

/// Where it stands; for the sun, where the camera that looks along its rays
/// does.
Vec3 light_place() noexcept {
  return engine::math::sub(kMiddle, engine::math::mul(shine(), kAway));
}

bool write_file(const char *path, const std::string &bytes) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << bytes;
  file.close();
  return !file.fail();
}

std::string sidecar(const char *guid) {
  return std::string("{\"schemaVersion\": 1, \"guid\": \"") + guid + "\"}\n";
}

/// A material that draws through the alpha-mask programs and cuts nothing out.
bool write_masked_material() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/textures", ec);
  std::filesystem::create_directories("assets/materials", ec);
  const std::vector<unsigned char> mask =
      engine::tests::uniform_rgb8_png(4U, 255U);
  return !ec && write_file(kMaskPath, std::string(mask.begin(), mask.end())) &&
         write_file((std::string(kMaskPath) + ".meta").c_str(),
                    sidecar(kMaskGuid)) &&
         write_file((std::string(kMaskedPath) + ".meta").c_str(),
                    sidecar(kMaskedGuid)) &&
         write_file(kMaskedPath,
                    std::string("{\"version\":4,\"albedo\":[0.9,0.04,0.04],"
                                "\"roughness\":0.9,\"alphaMode\":\"mask\","
                                "\"alphaCutoff\":0.5,"
                                "\"textures\":{\"opacity\":\"") +
                        kMaskGuid + "\"}}");
}

void remove_masked_material() {
  std::error_code ec{};
  for (const char *path : {kMaskPath, kMaskedPath}) {
    std::filesystem::remove(path, ec);
    std::filesystem::remove(std::string(path) + ".meta", ec);
  }
}

bool add_wall(World &world) noexcept {
  Transform wall{};
  wall.position = Vec3(0.0F, kMiddle.y, kWallZ);
  wall.rotation = engine::math::from_axis_angle(Vec3(1.0F, 0.0F, 0.0F),
                                                engine::math::kDetHalfPi);
  wall.scale = Vec3(1.2F, 1.0F, 1.2F);
  return engine::tests::add_builtin_mesh(world, "builtin://plane", wall,
                                         Vec3(0.8F, 0.8F, 0.8F)) !=
         kInvalidEntity;
}

/// The light under test, and with a lamp the sun behind the wall.
bool add_lights(World &world, Kind kind) noexcept {
  Transform at{};
  at.position = light_place();
  const Entity sky = world.create_scene_object();
  const Entity lamp = world.create_scene_object(at);
  if ((sky == kInvalidEntity) || (lamp == kInvalidEntity)) {
    return false;
  }
  engine::runtime::LightComponent sun{};
  sun.direction = (kind == Kind::Sun) ? shine() : Vec3(0.1F, -0.3F, 1.0F);
  sun.intensity = 3.0F;
  engine::runtime::SpotLightComponent spot{};
  spot.direction = shine();
  spot.intensity = 6.0F;
  spot.radius = 30.0F;
  spot.innerConeAngle = 0.6F;
  spot.outerConeAngle = 0.65F;
  spot.castShadow = true;
  engine::runtime::PointLightComponent point{};
  point.intensity = 6.0F;
  point.radius = 30.0F;
  point.castShadow = true;
  return world.add_light_component(sky, sun) &&
         ((kind != Kind::Spot) || world.add_spot_light_component(lamp, spot)) &&
         ((kind != Kind::Point) ||
          world.add_point_light_component(lamp, point));
}

/// Puts the one camera at `from`, turned to `target`, to look by parallel rays
/// with `flat`. The camera before it goes first, a frame ahead: with the clock
/// stopped the new one could not blend from it, and with none left it has
/// nothing to blend from.
bool look(Stage &stage, const Vec3 &from, const Vec3 &target,
          bool flat) noexcept {
  if ((stage.camera != kInvalidEntity) &&
      (!stage.world.destroy_entity(stage.camera) ||
       !stage.pipeline.execute_frame())) {
    return false;
  }
  Transform pose{};
  pose.position = from;
  if (!engine::math::look_rotation(engine::math::sub(target, from),
                                   Vec3(0.0F, 1.0F, 0.0F), &pose.rotation)) {
    return false;
  }
  engine::runtime::CameraComponent camera{};
  camera.projection = static_cast<std::uint32_t>(
      flat ? engine::math::CameraProjection::Orthographic
           : engine::math::CameraProjection::Perspective);
  camera.orthographicSize = 1.75F;
  stage.camera = stage.world.create_scene_object(pose);
  return (stage.camera != kInvalidEntity) &&
         stage.world.add_camera_component(stage.camera, camera);
}

/// The posts of the patch, in a wind of `strength` metres. Their phases are a
/// quarter of a turn apart, so that whatever the clock says one leans far to
/// the side.
bool set_posts(Stage &stage, float strength) noexcept {
  engine::runtime::FoliagePatchComponent posts{};
  posts.meshAssetIds[0] =
      engine::content::make_asset_id_from_path("builtin://cube");
  posts.albedo = kCasterColour;
  posts.roughness = 0.9F;
  posts.windStrength = strength;
  posts.instanceCount = 4U;
  for (std::uint32_t i = 0U; i < posts.instanceCount; ++i) {
    const auto place = static_cast<float>(i);
    posts.instances[i].offset = Vec3((place - 1.5F) * 3.5F, 0.0F, 0.0F);
    posts.instances[i].phase = place * engine::math::kDetHalfPi;
  }
  return stage.world.add_foliage_patch_component(stage.casters[0], posts);
}

bool build_posts(Stage &stage) noexcept {
  Transform patch{};
  patch.position = kMiddle;
  patch.scale = Vec3(0.2F, 1.7F, 0.2F);
  stage.casters[0] = stage.world.create_scene_object(patch);
  return (stage.casters[0] != kInvalidEntity) && set_posts(stage, 0.0F);
}

bool blow(Stage &stage) noexcept {
  return set_posts(stage, 0.3F) &&
         engine::tests::settle_frames(stage.pipeline, 12);
}

/// The sample's rigged character, side on, in its rest pose until it walks.
/// The second one's material has an alpha mask.
bool build_characters(Stage &stage) noexcept {
  std::array<char, 256> path{};
  std::snprintf(path.data(), path.size(), "%s/character.mesh",
                engine::active_config().assetMount);
  for (std::size_t i = 0U; i < stage.casters.size(); ++i) {
    Transform at{};
    at.position = Vec3((i == 0U) ? -0.75F : 0.75F, 0.0F, 0.0F);
    at.rotation = engine::math::from_axis_angle(Vec3(0.0F, 1.0F, 0.0F),
                                                engine::math::kDetHalfPi);
    engine::runtime::MeshComponent mesh{};
    mesh.meshAssetId = engine::content::make_asset_id_from_path(path.data());
    mesh.albedo = kCasterColour;
    mesh.roughness = 0.9F;
    if (i == 1U) {
      mesh.materialAssetId =
          engine::content::make_asset_id_from_path(kMaskedPath);
    }
    stage.casters[i] = stage.world.create_scene_object(at);
    if ((stage.casters[i] == kInvalidEntity) ||
        !stage.world.add_mesh_component(stage.casters[i], mesh)) {
      return false;
    }
  }
  return true;
}

/// Sets both walking, the second a quarter of a stride later.
bool walk(Stage &stage) noexcept {
  engine::runtime::AnimationComponent animation{};
  std::snprintf(animation.controllerPath, sizeof(animation.controllerPath),
                "%s/character.animctrl", engine::active_config().assetMount);
  for (const Entity character : stage.casters) {
    if (!stage.world.add_animation_component(character, animation) ||
        !engine::runtime::queue_anim_param(character, "speed", 1.0F) ||
        !engine::tests::settle_frames(stage.pipeline, 5)) {
      return false;
    }
  }
  return engine::tests::settle_frames(stage.pipeline, 8);
}

struct Casters final {
  const char *name;
  bool (*build)(Stage &stage) noexcept;
  bool (*move)(Stage &stage) noexcept;
};
constexpr std::array<Casters, 2> kCasters = {{
    {"posts in the wind", &build_posts, &blow},
    {"walking characters", &build_characters, &walk},
}};

/// Whether a pixel shows a caster. They are red, all else grey.
bool shows_caster(const CapturedFrame &frame, std::uint32_t x,
                  std::uint32_t y) noexcept {
  return frame.channel(x, y, 2U) > (2 * frame.channel(x, y, 0U));
}

/// For each pixel, how many steps to a neighbour, corner ones included, lead
/// to the nearest that shows a caster, or with `free` to the nearest that
/// shows none.
std::vector<int> steps_to(const CapturedFrame &frame, bool free) {
  const int width = static_cast<int>(frame.width);
  const int height = static_cast<int>(frame.height);
  std::vector<int> steps(static_cast<std::size_t>(width) *
                         static_cast<std::size_t>(height));
  const auto at = [&](int x, int y) -> int & {
    return steps[(static_cast<std::size_t>(y) *
                  static_cast<std::size_t>(width)) +
                 static_cast<std::size_t>(x)];
  };
  const auto from = [&](int x, int y, int dx, int dy) {
    const bool inside =
        (x + dx >= 0) && (x + dx < width) && (y + dy >= 0) && (y + dy < height);
    return inside ? at(x + dx, y + dy) + 1 : width + height;
  };
  // Once down and once up the picture: a nearest pixel lies on one side.
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const bool found = shows_caster(frame, static_cast<std::uint32_t>(x),
                                      static_cast<std::uint32_t>(y)) != free;
      at(x, y) = found ? 0
                       : std::min({from(x, y, -1, 0), from(x, y, -1, -1),
                                   from(x, y, 0, -1), from(x, y, 1, -1)});
    }
  }
  for (int y = height - 1; y >= 0; --y) {
    for (int x = width - 1; x >= 0; --x) {
      at(x, y) = std::min({at(x, y), from(x, y, 1, 0), from(x, y, 1, 1),
                           from(x, y, 0, 1), from(x, y, -1, 1)});
    }
  }
  return steps;
}

/// The casters as the light sees them.
struct Outline final {
  engine::renderer::CameraState camera{};
  CapturedFrame picture{};
  std::vector<int> outside{}; // steps to the nearest caster, 0 on one
  std::vector<int> inside{};  // steps to the nearest way past them all
};

bool take_outline(Stage &stage, Outline *out) {
  if (!engine::tests::capture_presented_frame(
          stage.pipeline, "shadow_motion_outline.tga", &out->picture)) {
    return false;
  }
  out->camera = engine::renderer::get_active_camera();
  out->outside = steps_to(out->picture, false);
  out->inside = steps_to(out->picture, true);
  return true;
}

/// The farthest a pixel of `now`'s casters lies from those of `before`.
int moved_by(const Outline &before, const Outline &now) noexcept {
  int most = 0;
  for (std::size_t i = 0U; i < now.outside.size(); ++i) {
    if (now.outside[i] == 0) {
      most = std::max(most, before.outside[i]);
    }
  }
  return most;
}

float light_at(const CapturedFrame &frame, int x, int y) noexcept {
  const std::array<float, 3> light = engine::tests::radiance_at(frame, x, y);
  return (light[0] + light[1] + light[2]) / 3.0F;
}

/// How the shadows on the wall sit behind the casters, in pixels of the
/// outline.
struct Fit final {
  int dark = 0;   // places of the wall in shadow
  int beside = 0; // the farthest of them from a caster's direction
  int bare = 0;   // the farthest a lit place lies inside a caster's outline
};

Fit compare(const Outline &outline, const CapturedFrame &plain,
            const CapturedFrame &shadowed) noexcept {
  constexpr float kLeastLight = 0.05F; // less is outside a spot light's cone
  constexpr int kStride = 2;
  const Vec3 eye = engine::renderer::get_active_camera().position;
  Fit fit{};
  for (int y = 0; y < static_cast<int>(plain.height); y += kStride) {
    for (int x = 0; x < static_cast<int>(plain.width); x += kStride) {
      const Vec3 ray = engine::tests::pixel_ray(plain, x, y);
      const float whole = light_at(plain, x, y);
      if ((ray.z >= 0.0F) || (whole < kLeastLight)) {
        continue;
      }
      const Vec3 place = engine::math::add(
          eye, engine::math::mul(ray, (kWallZ - eye.z) / ray.z));
      int column = 0;
      int row = 0;
      if (!engine::tests::pixel_of(outline.picture, outline.camera, place,
                                   &column, &row)) {
        continue;
      }
      const std::size_t seen =
          (static_cast<std::size_t>(row) * outline.picture.width) +
          static_cast<std::size_t>(column);
      // The filter leaves half the light where a caster's edge falls.
      if (light_at(shadowed, x, y) < (0.5F * whole)) {
        ++fit.dark;
        fit.beside = std::max(fit.beside, outline.outside[seen]);
      } else {
        fit.bare = std::max(fit.bare, outline.inside[seen]);
      }
    }
  }
  return fit;
}

/// Looks down the wall from between it and the casters, with the light's
/// shadows and without.
bool take_wall(Stage &stage, CapturedFrame *shadowed, CapturedFrame *plain) {
  const auto shadows = [&stage](bool on) {
    engine::tests::checked(engine::core::cvar_set_bool(stage.light.shadows, on),
                           stage.light.shadows);
    return engine::tests::settle_frames(stage.pipeline);
  };
  return look(stage, Vec3(0.0F, 5.0F, -0.9F), Vec3(0.0F, 0.9F, kWallZ),
              false) &&
         shadows(true) &&
         engine::tests::capture_presented_frame(
             stage.pipeline, "shadow_motion_wall.tga", shadowed) &&
         shadows(false) &&
         engine::tests::capture_presented_frame(
             stage.pipeline, "shadow_motion_plain.tga", plain) &&
         shadows(true);
}

/// Builds one scene, sets it moving and compares its shadows with its
/// casters. False when they do not fit, and says so.
bool check_scene(engine::EnginePipeline &pipeline, World &world,
                 const Casters &casters, const Light &light) {
  // At the casters a pixel of the outline is 5 mm wide and a texel of the
  // maps 5 to 8 mm. Each can be off by one.
  constexpr int kMostOff = 3;
  constexpr int kLeastMoved = 15;
  constexpr int kLeastDark = 1000; // the thinnest shadows fill 1900
  Stage stage{pipeline, world, light};
  engine::runtime::reset_world(world);
  Outline still{};
  Outline moved{};
  CapturedFrame shadowed{};
  CapturedFrame plain{};
  const bool taken =
      pipeline.set_frame_delta_override(kFrameSeconds) && add_wall(world) &&
      add_lights(world, light.kind) && casters.build(stage) &&
      look(stage, light_place(), kMiddle, light.kind == Kind::Sun) &&
      engine::tests::settle_frames(pipeline, 30) &&
      take_outline(stage, &still) && casters.move(stage) &&
      pipeline.set_frame_delta_override(0.0) && take_outline(stage, &moved) &&
      take_wall(stage, &shadowed, &plain);
  if (!taken) {
    std::fprintf(stderr, "FAIL: %s, %s: no picture\n", casters.name,
                 light.name);
    return false;
  }
  const int away = moved_by(still, moved);
  const Fit fit = compare(moved, plain, shadowed);
  std::printf(
      "%s, %s: moved by %d pixels; %d places of the wall are dark, up "
      "to %d pixels beside a caster, and lit ones up to %d behind one\n",
      casters.name, light.name, away, fit.dark, fit.beside, fit.bare);
  if (away < kLeastMoved) {
    std::fprintf(stderr, "FAIL: %s, %s: the casters hardly moved\n",
                 casters.name, light.name);
    return false;
  }
  if ((fit.dark < kLeastDark) || (fit.beside > kMostOff) ||
      (fit.bare > kMostOff)) {
    std::fprintf(stderr, "FAIL: %s, %s: the shadows do not fit the casters\n",
                 casters.name, light.name);
    return false;
  }
  return true;
}

int body(engine::EnginePipeline &pipeline, World &world) {
  engine::tests::show_plain_light();
  int failed = 0;
  for (const Casters &casters : kCasters) {
    for (const Light &light : kLights) {
      failed += check_scene(pipeline, world, casters, light) ? 0 : 1;
    }
  }
  pipeline.clear_frame_delta_override();
  return (failed == 0) ? 0 : 20;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root()) {
    return 1;
  }
  const bool wrote = write_masked_material();
  const int result =
      wrote ? engine::tests::run_gpu_scene_test("shadow_motion_gpu", &body) : 8;
  if (!wrote) {
    std::fprintf(stderr, "FAIL: the masked material could not be written\n");
  }
  remove_masked_material();
  return result;
}

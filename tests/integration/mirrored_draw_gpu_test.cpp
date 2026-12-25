// Verifies on the real render device that a mirrored object is drawn the
// right way out and casts the shadow its plain twin casts (#1686), a turned
// one under a mirrored parent while the game plays too (#1687), and that a
// lamp and the camera itself, hung on it, are mirrored with it (#1690).
//
// Everything a scene is about hangs under one entity. With that entity's
// scale at -1 along x the scene is its own mirror image, and as the camera and
// the lights stand in the plane it is mirrored in, or hang under the entity
// too, so is the picture: it has to be the plain scene's, read from right to
// left. A pass that draws a mirrored mesh's wrong sides loses the leaves, which
// have only one, with their shadows, and shows the insides of the boxes.
//
// One of the boxes is mirrored by itself, so every scene draws both kinds of
// one mesh in one material together. The plain picture is held to show its
// leaves or its decal, and the leaf's shadow, so that two wrong pictures
// cannot agree.

#include "../gpu_frame_points.h"
#include "../gpu_scene_fixture.h"
#include "../lit_ball.h"
#include "../project_asset.h"

#include "engine/content/asset_identity.h"
#include "engine/core/simulation_clock.h"
#include "engine/math/quat.h"
#include "engine/math/scalar.h"
#include "engine/math/vec3.h"
#include "engine/renderer/instance_set.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::Transform;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kRedPath = "assets/materials/mirrored_draw_red.mat";
constexpr const char *kRedGuid = "6a1d9c37-52be-4f08-93c4-b7e05d81a2f6";
constexpr Vec3 kRed(0.9F, 0.04F, 0.04F);

/// The layer the camera draws over its finished picture.
constexpr std::uint32_t kOverlayLayer = 0x2U;

constexpr Vec3 kEye(0.0F, 2.0F, 5.0F);
constexpr Vec3 kTarget(0.0F, 0.8F, 0.0F);
/// Which way the sun shines, and where a lamp stands.
constexpr Vec3 kShine(0.0F, -1.0F, -0.4F);
constexpr Vec3 kLamp(0.0F, 4.0F, 2.0F);
/// The middle of the leaf that casts, and a floor nothing stands over.
constexpr Vec3 kLeaf(1.1F, 1.3F, 0.0F);
constexpr Vec3 kOpenFloor(2.6F, 0.0F, -0.5F);

/// Leaves `transform` hanging under `parent`.
Transform under(const World &world, Entity parent,
                Transform transform) noexcept {
  transform.parentId = world.persistent_id(parent);
  return transform;
}

/// Turned a little to the side and well toward the camera and the lights.
engine::math::Quat leaf_turn() noexcept {
  using engine::math::from_axis_angle;
  return engine::math::mul(from_axis_angle(Vec3(1.0F, 0.0F, 0.0F), 0.87F),
                           from_axis_angle(Vec3(0.0F, 0.0F, 1.0F), -0.35F));
}

/// A plane a metre wide, which has only its one side.
bool add_leaf(World &world, Entity root, const Vec3 &at,
              std::uint32_t layers) noexcept {
  Transform leaf{};
  leaf.position = at;
  leaf.rotation = leaf_turn();
  leaf.scale = Vec3(0.1F, 1.0F, 0.1F);
  const Entity entity = engine::tests::add_builtin_mesh(
      world, "builtin://plane", under(world, root, leaf), kRed);
  engine::runtime::MeshComponent *mesh =
      (entity != kInvalidEntity) ? world.get_mesh_component_ptr(entity)
                                 : nullptr;
  if (mesh == nullptr) {
    return false;
  }
  mesh->layers = layers;
  return true;
}

/// Three boxes alike but for where they stand and how they are turned, the
/// last mirrored.
bool add_boxes(World &world, Entity root) noexcept {
  struct Box final {
    Vec3 at;
    float turn;
    float width;
  };
  constexpr std::array<Box, 3> kBoxes = {{
      {Vec3(-1.7F, 0.45F, 0.4F), 0.5F, 0.6F},
      {Vec3(-0.7F, 0.45F, -0.5F), 1.3F, 0.6F},
      {Vec3(0.2F, 0.45F, 0.6F), -0.4F, -0.6F},
  }};
  bool added = true;
  for (const Box &box : kBoxes) {
    Transform transform{};
    transform.position = box.at;
    transform.rotation =
        engine::math::from_axis_angle(Vec3(0.0F, 1.0F, 0.0F), box.turn);
    transform.scale = Vec3(box.width, 0.8F, 0.3F);
    added =
        added && (engine::tests::add_builtin_mesh(
                      world, "builtin://cube", under(world, root, transform),
                      Vec3(0.1F, 0.3F, 0.8F)) != kInvalidEntity);
  }
  return added;
}

bool add_floor(World &world) noexcept {
  Transform floor{};
  floor.scale = Vec3(2.0F, 1.0F, 2.0F);
  return engine::tests::add_builtin_mesh(world, "builtin://plane", floor,
                                         Vec3(0.8F, 0.8F, 0.8F)) !=
         kInvalidEntity;
}

bool add_sun(World &world, float intensity) noexcept {
  engine::runtime::LightComponent light{};
  light.direction = kShine;
  light.intensity = intensity;
  const Entity sun = world.create_scene_object();
  return (sun != kInvalidEntity) && world.add_light_component(sun, light);
}

bool add_spot(World &world) noexcept {
  Transform at{};
  at.position = kLamp;
  engine::runtime::SpotLightComponent light{};
  light.direction = engine::math::normalize(engine::math::mul(kLamp, -1.0F));
  light.intensity = 12.0F;
  light.radius = 30.0F;
  light.innerConeAngle = 0.7F;
  light.outerConeAngle = 0.75F;
  light.castShadow = true;
  const Entity lamp = world.create_scene_object(at);
  return add_sun(world, 0.0F) && (lamp != kInvalidEntity) &&
         world.add_spot_light_component(lamp, light);
}

bool add_bulb(World &world) noexcept {
  Transform at{};
  at.position = kLamp;
  engine::runtime::PointLightComponent light{};
  light.intensity = 12.0F;
  light.radius = 30.0F;
  light.castShadow = true;
  const Entity bulb = world.create_scene_object(at);
  return add_sun(world, 0.0F) && (bulb != kInvalidEntity) &&
         world.add_point_light_component(bulb, light);
}

/// A leaf that casts, one on the overlay layer, and the boxes.
bool add_things(World &world, Entity root) noexcept {
  return add_leaf(world, root, kLeaf, engine::math::kRenderLayerDefault) &&
         add_leaf(world, root, Vec3(-1.3F, 2.0F, 0.0F), kOverlayLayer) &&
         add_boxes(world, root);
}

/// The camera the picture is taken with, which draws the overlay layer too.
bool look(World &world, const Vec3 &from, const Vec3 &target) noexcept {
  if (!engine::tests::look_from(world, from, target)) {
    return false;
  }
  world.for_each<engine::runtime::CameraComponent>(
      [&world](Entity entity,
               const engine::runtime::CameraComponent &) noexcept {
        world.get_camera_component_ptr(entity)->overlayMask = kOverlayLayer;
      });
  return true;
}

bool build_sunlit(World &world, Entity root) noexcept {
  return add_things(world, root) && add_sun(world, 3.0F) &&
         look(world, kEye, kTarget);
}

bool build_spotlit(World &world, Entity root) noexcept {
  return add_things(world, root) && add_spot(world) &&
         look(world, kEye, kTarget);
}

/// Lit by a lamp that hangs to one side and is turned to shine across.
bool build_lamplit(World &world, Entity root) noexcept {
  const Vec3 down(0.0F, -1.0F, 0.0F);
  Transform at{};
  at.position = Vec3(-1.6F, 3.4F, 2.2F);
  at.rotation = engine::math::from_to(
      down, engine::math::sub(Vec3(0.4F, 0.0F, 0.2F), at.position));
  engine::runtime::SpotLightComponent light{};
  light.direction = down;
  light.intensity = 12.0F;
  light.radius = 30.0F;
  light.innerConeAngle = 0.45F;
  light.outerConeAngle = 0.5F;
  light.castShadow = true;
  const Entity lamp = world.create_scene_object(under(world, root, at));
  return add_things(world, root) && add_sun(world, 0.0F) &&
         (lamp != kInvalidEntity) &&
         world.add_spot_light_component(lamp, light) &&
         look(world, kEye, kTarget);
}

/// Seen by a camera that hangs to one side and looks across.
bool build_filmed(World &world, Entity root) noexcept {
  if (!add_things(world, root) || !add_spot(world) ||
      !look(world, Vec3(1.5F, 2.4F, 4.6F), kTarget)) {
    return false;
  }
  Entity camera = kInvalidEntity;
  world.for_each<engine::runtime::CameraComponent>(
      [&camera](Entity entity,
                const engine::runtime::CameraComponent &) noexcept {
        camera = entity;
      });
  Transform at{};
  return world.get_transform(camera, &at) &&
         world.add_transform(camera, under(world, root, at));
}

bool build_bulblit(World &world, Entity root) noexcept {
  return add_things(world, root) && add_bulb(world) &&
         look(world, kEye, kTarget);
}

/// The camera sees a screen that shows what a scene capture sees from where
/// the camera stands in the other scenes.
bool build_captured(World &world, Entity root) noexcept {
  Transform eye{};
  eye.position = kEye;
  Transform screen{};
  screen.position = Vec3(0.0F, 2.0F, 20.0F);
  screen.scale = Vec3(6.0F, 4.0F, 0.2F);
  if (!engine::math::look_rotation(engine::math::sub(kTarget, kEye),
                                   Vec3(0.0F, 1.0F, 0.0F), &eye.rotation)) {
    return false;
  }
  const Entity capture = world.create_scene_object(eye);
  const Entity shown = engine::tests::add_builtin_mesh(
      world, "builtin://cube", screen, Vec3(1.0F, 1.0F, 1.0F));
  if ((capture == kInvalidEntity) || (shown == kInvalidEntity) ||
      !world.add_scene_capture_component(
          capture, engine::runtime::SceneCaptureComponent{})) {
    return false;
  }
  world.get_mesh_component_ptr(shown)->sceneCaptureSourceId =
      world.persistent_id(capture);
  return add_things(world, root) && add_sun(world, 3.0F) &&
         look(world, Vec3(0.0F, 2.0F, 24.0F), screen.position);
}

/// A field of leaves from one Mesh Scatter, tilted toward the camera.
bool build_scattered(World &world, Entity root) noexcept {
  Transform field{};
  field.position = Vec3(0.7F, 1.0F, 0.0F);
  field.rotation = engine::math::from_axis_angle(Vec3(1.0F, 0.0F, 0.0F), 0.6F);
  engine::runtime::MeshScatterComponent leaves{};
  leaves.meshAssetId =
      engine::content::make_asset_id_from_path("builtin://plane");
  leaves.materialAssetId = engine::content::make_asset_id_from_path(kRedPath);
  leaves.count = 24U;
  leaves.size = Vec3(3.0F, 0.0F, 1.6F);
  leaves.minScale = 0.02F;
  leaves.maxScale = 0.05F;
  const Entity entity = world.create_scene_object(under(world, root, field));
  return (entity != kInvalidEntity) && world.add_mesh_scatter(entity, leaves) &&
         add_sun(world, 3.0F) && look(world, kEye, kTarget);
}

/// A decal over part of the floor and of the boxes, with the camera inside its
/// box.
bool build_painted(World &world, Entity root) noexcept {
  Transform at{};
  at.position = Vec3(1.6F, 0.5F, 1.0F);
  engine::runtime::DecalComponent paint{};
  paint.materialAssetId = engine::content::make_asset_id_from_path(kRedPath);
  paint.size = Vec3(4.0F, 5.0F, 14.0F);
  const Entity decal = world.create_scene_object(under(world, root, at));
  return (decal != kInvalidEntity) && world.add_decal(decal, paint) &&
         add_boxes(world, root) && add_sun(world, 3.0F) &&
         look(world, kEye, kTarget);
}

/// Which light the leaf's shadow is held to in the plain picture.
enum class Shadow { None, Sun, Lamp };

struct Scene final {
  const char *name;
  const char *picture; // the start of its two pictures' file names
  bool (*build)(World &world, Entity root) noexcept;
  Shadow shadow;
  std::size_t red; // the pixels its leaves or its decal cover, less a tenth
  const char *off = nullptr; // a console variable to draw it without
};
constexpr std::array<Scene, 10> kScenes = {{
    {"sun", "mirrored_sun", &build_sunlit, Shadow::Sun, 22000U},
    {"sun, forward path", "mirrored_forward", &build_sunlit, Shadow::Sun,
     22000U, "r_deferred"},
    {"spot light", "mirrored_spot", &build_spotlit, Shadow::Lamp, 22000U},
    {"point light", "mirrored_point", &build_bulblit, Shadow::Lamp, 22000U},
    {"carried lamp", "mirrored_lamp", &build_lamplit, Shadow::None, 22000U},
    {"carried camera", "mirrored_camera", &build_filmed, Shadow::None, 26000U},
    {"scene capture", "mirrored_capture", &build_captured, Shadow::None,
     12000U},
    {"scatter as a set", "mirrored_set", &build_scattered, Shadow::None,
     26000U},
    {"scatter as draws", "mirrored_scatter", &build_scattered, Shadow::None,
     26000U, "r_instance_sets"},
    {"decal", "mirrored_decal", &build_painted, Shadow::None, 200000U},
}};

bool take(engine::EnginePipeline &pipeline, World &world, const Scene &scene,
          bool mirrored, CapturedFrame *out) {
  engine::runtime::reset_world(world);
  Transform at{};
  at.scale.x = mirrored ? -1.0F : 1.0F;
  const Entity root = world.create_scene_object(at);
  const std::string path =
      std::string(scene.picture) + (mirrored ? "_mirrored.tga" : "_plain.tga");
  return (root != kInvalidEntity) && add_floor(world) &&
         scene.build(world, root) &&
         engine::tests::settle_frames(pipeline, 10) &&
         engine::tests::capture_presented_frame(pipeline, path.c_str(), out);
}

/// `frame` read from right to left.
CapturedFrame mirror_image(const CapturedFrame &frame) {
  CapturedFrame image = frame;
  for (std::uint32_t y = 0U; y < frame.height; ++y) {
    for (std::uint32_t x = 0U; x < frame.width; ++x) {
      const std::size_t row = static_cast<std::size_t>(y) * frame.width;
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        image.bgra[((row + x) * 4U) + c] =
            frame.channel(frame.width - 1U - x, y, c);
      }
    }
  }
  return image;
}

std::size_t red_pixels(const CapturedFrame &frame) noexcept {
  std::size_t count = 0U;
  for (std::uint32_t y = 0U; y < frame.height; ++y) {
    for (std::uint32_t x = 0U; x < frame.width; ++x) {
      count +=
          (frame.channel(x, y, 2U) > (2 * frame.channel(x, y, 1U))) ? 1U : 0U;
    }
  }
  return count;
}

float light_at(const CapturedFrame &frame, const Vec3 &place) noexcept {
  int x = 0;
  int y = 0;
  if (!engine::tests::pixel_of(frame, place, &x, &y)) {
    return -1.0F;
  }
  const std::array<float, 3> light = engine::tests::radiance_at(frame, x, y);
  return (light[0] + light[1] + light[2]) / 3.0F;
}

/// How much of the open floor's light is left behind the leaf, for the last
/// picture taken.
float light_behind_leaf(const CapturedFrame &frame, Shadow shadow) noexcept {
  const Vec3 way =
      (shadow == Shadow::Sun) ? kShine : engine::math::sub(kLeaf, kLamp);
  const Vec3 behind =
      engine::math::add(kLeaf, engine::math::mul(way, kLeaf.y / -way.y));
  return light_at(frame, behind) / light_at(frame, kOpenFloor);
}

/// Takes `scene` plain and mirrored. False, saying why, when the one picture
/// is not the other's mirror image or does not show what it is about.
bool check_scene(engine::EnginePipeline &pipeline, World &world,
                 const Scene &scene) {
  // Corners land on a grid finer than a pixel, so a few of the thousands of
  // pixels and shadow texels along edges fall on the other side of theirs. A
  // leaf, a box or a shadow that is missing is thousands of pixels.
  constexpr std::size_t kMostUnlike = 200U;
  // Of 255 levels. Where both pictures show the same surface in the same light
  // they round to within one of each other.
  constexpr int kMostOff = 8;
  constexpr float kMostLight = 0.5F;
  const auto switch_to = [&scene](bool on) noexcept {
    if (scene.off != nullptr) {
      engine::tests::checked(engine::core::cvar_set_bool(scene.off, on),
                             scene.off);
    }
  };
  CapturedFrame plain{};
  CapturedFrame mirrored{};
  switch_to(false);
  const bool taken = take(pipeline, world, scene, false, &plain);
  const float left = (taken && (scene.shadow != Shadow::None))
                         ? light_behind_leaf(plain, scene.shadow)
                         : 0.0F;
  const bool both = taken && take(pipeline, world, scene, true, &mirrored);
  switch_to(true);
  if (!both) {
    std::fprintf(stderr, "FAIL: %s: no picture\n", scene.name);
    return false;
  }
  const std::size_t red = red_pixels(plain);
  const std::size_t off =
      engine::tests::differing_pixels(plain, mirror_image(mirrored), kMostOff);
  std::printf("%s: %zu red pixels, %.0f%% of the light behind the leaf; %zu "
              "pixels unlike their mirror image\n",
              scene.name, red, static_cast<double>(100.0F * left), off);
  if ((red < scene.red) || (left < 0.0F) || (left > kMostLight)) {
    std::fprintf(stderr,
                 "FAIL: %s: the plain picture lacks its leaves, its decal or "
                 "the leaf's shadow\n",
                 scene.name);
    return false;
  }
  if (off > kMostUnlike) {
    std::fprintf(stderr, "FAIL: %s: mirrored, it is not the mirror image\n",
                 scene.name);
    return false;
  }
  return true;
}

int body(engine::EnginePipeline &pipeline, World &world) {
  engine::tests::show_plain_light();
  if (!pipeline.set_frame_delta_override(engine::core::kFixedDeltaSeconds)) {
    return 20;
  }
  int failed = 0;
  for (const Scene &scene : kScenes) {
    failed += check_scene(pipeline, world, scene) ? 0 : 1;
  }
  if (!engine::renderer::renderer_draws_instance_sets()) {
    std::printf("no GPU instance sets here: both scatters drew as draws\n");
  }
  pipeline.clear_frame_delta_override();
  return (failed == 0) ? 0 : 21;
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root()) {
    return 1;
  }
  const engine::tests::ProjectAsset red(
      kRedPath, kRedGuid, engine::tests::plain_material_text(kRed));
  if (!red.written()) {
    std::fprintf(stderr, "FAIL: the material could not be written\n");
    return 8;
  }
  return engine::tests::run_gpu_scene_test("mirrored_draw_gpu", &body);
}

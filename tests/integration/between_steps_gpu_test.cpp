// Verifies on the real render device that the picture of a moment between two
// fixed steps is the one of that moment (#1689): everything that moves is
// drawn on its way from the last step's pose to this one's, its lamps, its
// plants, its particles (#1692) and the view of its scene capture like its
// meshes. A lamp left where the step ends is ahead of its own model, lights the
// floor from there and throws the model's shadow to its side.
//
// What a scene is about rides on a carrier that slides and turns in one step,
// and the clock is held halfway through that step. The picture has to be the
// one of the same things standing still, each by itself, where the carrier has
// taken them by then. A third picture, with all but the meshes standing where
// the step ends, shows that the scene would tell the two apart.

#include "../gpu_scene_fixture.h"
#include "../lit_ball.h"
#include "../project_asset.h"

#include "engine/content/asset_identity.h"
#include "engine/core/engine_stats.h"
#include "engine/core/simulation_clock.h"
#include "engine/math/quat.h"
#include "engine/math/vec3.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace {

using engine::math::Quat;
using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::Transform;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kRedPath = "assets/materials/between_steps_red.mat";
constexpr const char *kRedGuid = "b3e4f7a1-0c58-4d2b-8a96-5f1d7c30e942";
constexpr Vec3 kRed(0.9F, 0.04F, 0.04F);
constexpr const char *kDotsPath = "assets/between_steps_dots.particles";
constexpr const char *kDotsGuid = "7e19c4b2-6a3d-4f58-9b07-2d8e5fa1c463";
constexpr engine::tests::StillDots kDots{
    .atOnce = 60, .spread = 0.5F, .size = 0.15F, .color = kRed};

constexpr Vec3 kEye(0.0F, 2.6F, 5.0F);
constexpr Vec3 kTarget(0.0F, 0.6F, 0.0F);

/// How a scene is put up: on a carrier under way, or without one, where the
/// meshes and the other things are so much of the way through its step.
struct Ride final {
  Entity carrier = kInvalidEntity;
  float meshes = 0.0F;
  float others = 0.0F;
};

/// The carrier's pose before its step, and after it.
Transform carrier_pose(bool after) noexcept {
  Transform pose{};
  pose.position = after ? Vec3(0.5F, 0.0F, -0.2F) : Vec3(-0.5F, 0.0F, 0.2F);
  pose.rotation = engine::math::from_axis_angle(Vec3(0.0F, 1.0F, 0.0F),
                                                after ? 0.6F : -0.2F);
  return pose;
}

/// The world pose of something that has `seat` on `carrier`.
Transform seated(const Transform &carrier, const Transform &seat) noexcept {
  Transform pose = seat;
  pose.position = engine::math::add(
      carrier.position,
      engine::math::rotate_vector(seat.position, carrier.rotation));
  pose.rotation = engine::math::mul(carrier.rotation, seat.rotation);
  return pose;
}

/// `seat` on the carrier of `ride`, or, when it has none, the pose such a seat
/// reaches `way` through the step: a line between its places, an arc between
/// its rotations.
Transform placed(const World &world, const Ride &ride, float way,
                 Transform seat) noexcept {
  if (ride.carrier != kInvalidEntity) {
    seat.parentId = world.persistent_id(ride.carrier);
    return seat;
  }
  const Transform from = seated(carrier_pose(false), seat);
  const Transform to = seated(carrier_pose(true), seat);
  seat.position = engine::math::add(
      from.position,
      engine::math::mul(engine::math::sub(to.position, from.position), way));
  seat.rotation = engine::math::slerp(from.rotation, to.rotation, way);
  return seat;
}

/// An entity for something other than a mesh.
Entity add_other(World &world, const Ride &ride,
                 const Transform &seat) noexcept {
  return world.create_scene_object(placed(world, ride, ride.others, seat));
}

Transform standing(const Vec3 &at, const Vec3 &size) noexcept {
  Transform transform{};
  transform.position = at;
  transform.scale = size;
  return transform;
}

/// A floor with two posts, and a ball and a box on the carrier.
bool add_things(World &world, const Ride &ride) noexcept {
  using engine::tests::add_builtin_mesh;
  const Vec3 post(0.3F, 0.9F, 0.3F);
  const Vec3 grey(0.8F, 0.8F, 0.8F);
  const Vec3 blue(0.1F, 0.3F, 0.8F);
  const Transform ball =
      standing(Vec3(0.0F, 0.6F, 0.0F), Vec3(0.7F, 0.7F, 0.7F));
  Transform box = standing(Vec3(0.9F, 0.3F, 0.7F), Vec3(0.6F, 0.6F, 0.3F));
  box.rotation = engine::math::from_axis_angle(Vec3(0.0F, 1.0F, 0.0F), 0.4F);
  return (add_builtin_mesh(world, "builtin://plane",
                           standing(Vec3(), Vec3(2.0F, 1.0F, 2.0F)),
                           grey) != kInvalidEntity) &&
         (add_builtin_mesh(world, "builtin://cube",
                           standing(Vec3(-1.7F, 0.45F, 0.3F), post),
                           grey) != kInvalidEntity) &&
         (add_builtin_mesh(world, "builtin://cube",
                           standing(Vec3(1.8F, 0.45F, -0.6F), post),
                           grey) != kInvalidEntity) &&
         (add_builtin_mesh(world, "builtin://sphere",
                           placed(world, ride, ride.meshes, ball),
                           blue) != kInvalidEntity) &&
         (add_builtin_mesh(world, "builtin://cube",
                           placed(world, ride, ride.meshes, box),
                           blue) != kInvalidEntity);
}

/// The sun, in `pose`.
bool add_sun(World &world, const Transform &pose, float intensity) noexcept {
  engine::runtime::LightComponent light{};
  light.direction = Vec3(0.5F, -1.0F, -0.4F);
  light.intensity = intensity;
  const Entity sun = world.create_scene_object(pose);
  return (sun != kInvalidEntity) && world.add_light_component(sun, light);
}

bool look(World &world) noexcept {
  return engine::tests::look_from(world, kEye, kTarget);
}

bool build_sunlit(World &world, const Ride &ride) noexcept {
  return add_things(world, ride) &&
         add_sun(world, placed(world, ride, ride.others, Transform{}), 3.0F) &&
         look(world);
}

/// Where a lamp hangs on the carrier: over the ball.
Transform lamp_seat() noexcept {
  return standing(Vec3(0.1F, 2.4F, 0.1F), Vec3(1.0F, 1.0F, 1.0F));
}

bool build_spotlit(World &world, const Ride &ride) noexcept {
  engine::runtime::SpotLightComponent light{};
  light.direction = Vec3(0.3F, -1.0F, 0.1F);
  light.intensity = 6.0F;
  light.radius = 30.0F;
  light.innerConeAngle = 0.7F;
  light.outerConeAngle = 0.75F;
  light.castShadow = true;
  const Entity lamp = add_other(world, ride, lamp_seat());
  return add_things(world, ride) && add_sun(world, Transform{}, 0.0F) &&
         (lamp != kInvalidEntity) &&
         world.add_spot_light_component(lamp, light) && look(world);
}

bool build_bulblit(World &world, const Ride &ride) noexcept {
  engine::runtime::PointLightComponent light{};
  light.intensity = 6.0F;
  light.radius = 30.0F;
  light.castShadow = true;
  const Entity bulb = add_other(world, ride, lamp_seat());
  return add_things(world, ride) && add_sun(world, Transform{}, 0.0F) &&
         (bulb != kInvalidEntity) &&
         world.add_point_light_component(bulb, light) && look(world);
}

/// The camera sees a screen that shows what a scene capture on the carrier
/// sees.
bool build_captured(World &world, const Ride &ride) noexcept {
  Transform eye{};
  eye.position = Vec3(0.0F, 2.0F, 4.0F);
  if (!engine::math::look_rotation(engine::math::sub(kTarget, eye.position),
                                   Vec3(0.0F, 1.0F, 0.0F), &eye.rotation)) {
    return false;
  }
  const Transform screen =
      standing(Vec3(0.0F, 2.0F, 20.0F), Vec3(6.0F, 4.0F, 0.2F));
  const Entity capture = add_other(world, ride, eye);
  const Entity shown = engine::tests::add_builtin_mesh(
      world, "builtin://cube", screen, Vec3(1.0F, 1.0F, 1.0F));
  if ((capture == kInvalidEntity) || (shown == kInvalidEntity) ||
      !world.add_scene_capture_component(
          capture, engine::runtime::SceneCaptureComponent{})) {
    return false;
  }
  world.get_mesh_component_ptr(shown)->sceneCaptureSourceId =
      world.persistent_id(capture);
  return add_things(world, ride) && add_sun(world, Transform{}, 3.0F) &&
         engine::tests::look_from(world, Vec3(0.0F, 2.0F, 24.0F),
                                  screen.position);
}

/// Three plants of one patch, in no wind.
bool build_planted(World &world, const Ride &ride) noexcept {
  engine::runtime::FoliagePatchComponent plants{};
  plants.meshAssetIds[0] =
      engine::content::make_asset_id_from_path("builtin://pyramid");
  plants.albedo = kRed;
  plants.windStrength = 0.0F;
  plants.instanceCount = 3U;
  for (std::uint32_t i = 0U; i < plants.instanceCount; ++i) {
    const auto place = static_cast<float>(i);
    plants.instances[i].offset = Vec3(place - 1.0F, 0.5F, 1.2F - place);
    plants.instances[i].scale = 0.8F;
  }
  const Entity patch = add_other(world, ride, Transform{});
  return add_things(world, ride) && (patch != kInvalidEntity) &&
         world.add_foliage_patch_component(patch, plants) &&
         add_sun(world, Transform{}, 3.0F) && look(world);
}

bool build_scattered(World &world, const Ride &ride) noexcept {
  engine::runtime::MeshScatterComponent stones{};
  stones.meshAssetId =
      engine::content::make_asset_id_from_path("builtin://cube");
  stones.materialAssetId = engine::content::make_asset_id_from_path(kRedPath);
  stones.count = 24U;
  stones.size = Vec3(3.0F, 0.0F, 2.0F);
  stones.minScale = 0.1F;
  stones.maxScale = 0.25F;
  const Entity field = add_other(world, ride, Transform{});
  return add_things(world, ride) && (field != kInvalidEntity) &&
         world.add_mesh_scatter(field, stones) &&
         add_sun(world, Transform{}, 3.0F) && look(world);
}

bool build_painted(World &world, const Ride &ride) noexcept {
  engine::runtime::DecalComponent paint{};
  paint.materialAssetId = engine::content::make_asset_id_from_path(kRedPath);
  paint.size = Vec3(1.2F, 2.0F, 1.8F);
  const Entity decal = add_other(
      world, ride, standing(Vec3(-0.6F, 0.0F, 0.8F), Vec3(1.0F, 1.0F, 1.0F)));
  return add_things(world, ride) && (decal != kInvalidEntity) &&
         world.add_decal(decal, paint) && add_sun(world, Transform{}, 3.0F) &&
         look(world);
}

/// A cloud of dots that ride along with their emitter.
bool build_sparkling(World &world, const Ride &ride) noexcept {
  engine::runtime::ParticleEmitterComponent dots{};
  dots.seed = 7U;
  dots.worldSpace = false;
  const Entity cloud = add_other(
      world, ride, standing(Vec3(-0.6F, 1.0F, 0.8F), Vec3(1.0F, 1.0F, 1.0F)));
  return engine::content::parse_asset_guid(kDotsGuid, &dots.systemRef.guid) &&
         add_things(world, ride) && (cloud != kInvalidEntity) &&
         world.add_particle_emitter(cloud, dots) &&
         add_sun(world, Transform{}, 3.0F) && look(world);
}

struct Scene final {
  const char *name;
  const char *picture; // the start of its pictures' file names
  bool (*build)(World &world, const Ride &ride) noexcept;
  const char *off = nullptr; // a console variable to draw it without
};
constexpr std::array<Scene, 9> kScenes = {{
    {"sun", "between_sun", &build_sunlit},
    {"spot light", "between_spot", &build_spotlit},
    {"point light", "between_point", &build_bulblit},
    {"scene capture", "between_capture", &build_captured},
    {"plants", "between_plants", &build_planted},
    {"scatter as a set", "between_set", &build_scattered},
    {"scatter as draws", "between_scatter", &build_scattered,
     "r_instance_sets"},
    {"decal", "between_decal", &build_painted},
    {"particles", "between_particles", &build_sparkling},
}};

bool settle(engine::EnginePipeline &pipeline) noexcept {
  return pipeline.set_frame_delta_override(engine::core::kFixedDeltaSeconds) &&
         engine::tests::settle_frames(pipeline, 8);
}

/// How far between the last two fixed steps the last frame was drawn.
float drawn_at() noexcept {
  return engine::core::get_engine_stats().interpolationAlpha;
}

/// The picture of `scene` on its carrier with the clock held halfway through
/// the step in which that moves, and in `outWay` how far through exactly.
bool take_moving(engine::EnginePipeline &pipeline, World &world,
                 const Scene &scene, float *outWay, CapturedFrame *out) {
  engine::runtime::reset_world(world);
  Ride ride{};
  ride.carrier = world.create_scene_object(carrier_pose(false));
  if ((ride.carrier == kInvalidEntity) || !scene.build(world, ride) ||
      !settle(pipeline) ||
      !world.add_transform(ride.carrier, carrier_pose(true))) {
    return false;
  }
  // What the last frame left over, one step and half of another.
  const double seconds = engine::core::kFixedDeltaSeconds *
                         (1.5 - static_cast<double>(drawn_at()));
  const std::string path = std::string(scene.picture) + "_moving.tga";
  if (!pipeline.set_frame_delta_override(seconds) ||
      !engine::tests::settle_frames(pipeline, 1) ||
      !pipeline.set_frame_delta_override(0.0) ||
      !engine::tests::capture_presented_frame(pipeline, path.c_str(), out)) {
    return false;
  }
  *outWay = drawn_at();
  return (*outWay > 0.4F) && (*outWay < 0.6F);
}

/// The picture of `scene` standing still.
bool take_still(engine::EnginePipeline &pipeline, World &world,
                const Scene &scene, const Ride &ride, const char *name,
                CapturedFrame *out) {
  engine::runtime::reset_world(world);
  const std::string path = std::string(scene.picture) + name;
  return scene.build(world, ride) && settle(pipeline) &&
         engine::tests::capture_presented_frame(pipeline, path.c_str(), out);
}

/// Takes the three pictures of `scene`. False, saying why, when the moving one
/// is not the one of its moment or could not have been told from a wrong one.
bool check_scene(engine::EnginePipeline &pipeline, World &world,
                 const Scene &scene) {
  // Of 255 levels. Where two pictures show the same surface in the same light
  // they round to within one of each other.
  constexpr int kMostOff = 8;
  // The pixels along edges, of things and of shadows, that fall on the other
  // side of theirs because a pose is a rounding off.
  constexpr std::size_t kMostUnlike = 200U;
  constexpr std::size_t kLeastTold = 2000U;
  const auto switch_to = [&scene](bool on) noexcept {
    if (scene.off != nullptr) {
      engine::tests::checked(engine::core::cvar_set_bool(scene.off, on),
                             scene.off);
    }
  };
  float way = 0.0F;
  CapturedFrame moving{};
  CapturedFrame still{};
  CapturedFrame ahead{};
  switch_to(false);
  const bool taken =
      take_moving(pipeline, world, scene, &way, &moving) &&
      take_still(pipeline, world, scene, Ride{kInvalidEntity, way, way},
                 "_still.tga", &still) &&
      take_still(pipeline, world, scene, Ride{kInvalidEntity, way, 1.0F},
                 "_ahead.tga", &ahead);
  switch_to(true);
  if (!taken) {
    std::fprintf(stderr, "FAIL: %s: no pictures\n", scene.name);
    return false;
  }
  const std::size_t off =
      engine::tests::differing_pixels(moving, still, kMostOff);
  const std::size_t told =
      engine::tests::differing_pixels(ahead, still, kMostOff, 0U);
  std::printf("%s: %.3f of the way through the step, %zu pixels unlike the "
              "still scene; with the rest at the step's end %zu would be\n",
              scene.name, static_cast<double>(way), off, told);
  if (told < kLeastTold) {
    std::fprintf(stderr, "FAIL: %s: the scene does not show where it is\n",
                 scene.name);
    return false;
  }
  if (off > kMostUnlike) {
    std::fprintf(stderr, "FAIL: %s: it is not drawn where it is by then\n",
                 scene.name);
    return false;
  }
  return true;
}

int body(engine::EnginePipeline &pipeline, World &world) {
  engine::tests::show_plain_light();
  int failed = 0;
  for (const Scene &scene : kScenes) {
    failed += check_scene(pipeline, world, scene) ? 0 : 1;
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
  const engine::tests::ProjectAsset dots(kDotsPath, kDotsGuid,
                                         engine::tests::still_dots_text(kDots));
  if (!red.written() || !dots.written()) {
    std::fprintf(stderr, "FAIL: the test's assets could not be written\n");
    return 8;
  }
  return engine::tests::run_gpu_scene_test("between_steps_gpu", &body);
}

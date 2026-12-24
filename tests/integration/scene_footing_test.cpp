// Verifies that what the sample's scenes place on the ground stands on it
// (#1679), so that a shadow starts at the feet of what casts it: the props and
// the player where the scenes place them, and the player in play, where a
// Character Controller stands it on its capsule, from the first step on and
// again once its script has brought it back from the water. The scenes load
// and run through the production pipeline, headless, and rays cast down
// through the physics world find the ground.

#include "engine/engine.h"
#include "engine/math/vec3.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"

#include "../asset_root.h"
#include "../user_data_folder.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <span>
#include <system_error>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::Transform;

constexpr double kStepSeconds = 1.0 / 60.0;
constexpr const char *kPlayer = "Player";

/// The most an origin may lie off the ground, in metres. The scenes place
/// things to the centimetre, and what a sweep of the player's capsule leaves
/// is far less than this.
constexpr float kMostOff = 0.001F;

/// Just above the height that the player's script brings it back from, and
/// below everything it could stand on.
constexpr float kInTheWater = -5.9F;

/// A scene and what stands on its ground, each with its origin at its foot.
/// All else that it draws hangs on purpose: coins, platforms, a rock that is
/// about to fall, the planks of a dock.
struct Scene final {
  const char *path;
  std::span<const char *const> standing;
};
constexpr std::array<const char *, 2> kCoinRun = {kPlayer, "Goal"};
constexpr std::array<const char *, 14> kIslandTemplate = {
    kPlayer, "Signpost",  "Goal",      "Tree1",    "Tree2",
    "Tree3", "RockLarge", "RockSmall", "Crate",    "Barrel",
    "Bush1", "Bush2",     "Mushroom1", "Mushroom2"};
constexpr std::array<Scene, 2> kScenes = {{
    {"assets/coin_run.scene", kCoinRun},
    {"assets/templates/island_hopper.scene", kIslandTemplate},
}};

engine::runtime::World *g_world = nullptr;
void capture_world(engine::runtime::World *world) noexcept { g_world = world; }

bool g_playing = false;
bool bridge_is_playing() noexcept { return g_playing; }
bool bridge_is_paused() noexcept { return false; }

bool frame(engine::EnginePipeline &pipeline) noexcept {
  return pipeline.set_frame_delta_override(kStepSeconds) &&
         pipeline.execute_frame();
}

/// How far the origin of the entity `name` lies above the ground, in metres,
/// below 0 when it is inside. False without such an entity, or with no ground
/// within half a metre.
bool height_over_ground(const char *name, float *outHeight) noexcept {
  constexpr float kReach = 0.5F;
  const Entity entity = g_world->find_entity_by_name(name);
  Transform pose{};
  if (!g_world->get_transform(entity, &pose)) {
    return false;
  }
  const Vec3 above = engine::math::add(pose.position, Vec3(0.0F, kReach, 0.0F));
  engine::runtime::PhysicsRaycastHit ground{};
  if (!engine::runtime::raycast(*g_world, above, Vec3(0.0F, -1.0F, 0.0F),
                                2.0F * kReach, &ground, entity)) {
    return false;
  }
  *outHeight = ground.distance - kReach;
  return true;
}

/// Whether the entity `name` stands on the ground; says so when it does not.
bool stands(const Scene &scene, const char *name, const char *when) noexcept {
  float height = 0.0F;
  if (!height_over_ground(name, &height)) {
    std::fprintf(stderr, "FAIL: %s: no ground under %s %s\n", scene.path, name,
                 when);
    return false;
  }
  if (std::fabs(height) > kMostOff) {
    std::fprintf(stderr, "FAIL: %s: %s is %.1f cm off the ground %s\n",
                 scene.path, name, static_cast<double>(height) * 100.0, when);
    return false;
  }
  return true;
}

/// Plays a second of the scene; whether the player stands on the ground after
/// every step of it. Stops at the first where it does not.
bool stands_for_a_second(engine::EnginePipeline &pipeline, const Scene &scene,
                         const char *when) noexcept {
  for (int step = 0; step < 60; ++step) {
    if (!frame(pipeline) || !stands(scene, kPlayer, when)) {
      return false;
    }
  }
  return true;
}

/// Puts the player into the water and lets it sink until its script has
/// brought it back, which is a matter of a few steps. It has to fall there of
/// itself: a character that still counts as standing would be set down on the
/// ground from any height its controller can step.
bool fall_into_the_water(engine::EnginePipeline &pipeline) noexcept {
  const Entity player = g_world->find_entity_by_name(kPlayer);
  Transform pose{};
  if (!g_world->get_transform(player, &pose)) {
    return false;
  }
  pose.position.y = kInTheWater;
  if (!g_world->add_transform(player, pose)) {
    return false;
  }
  for (int step = 0; step < 60; ++step) {
    if (!frame(pipeline) || !g_world->get_transform(player, &pose)) {
      return false;
    }
    if (pose.position.y > (kInTheWater + 1.0F)) {
      return true;
    }
  }
  return false;
}

/// The number of failed checks of one scene.
int check_scene(engine::EnginePipeline &pipeline, const Scene &scene) noexcept {
  g_playing = false;
  engine::runtime::reset_world(*g_world);
  if (!engine::scripting::request_scene_load(scene.path) || !frame(pipeline)) {
    std::fprintf(stderr, "FAIL: %s does not load\n", scene.path);
    return 1;
  }
  int failures = 0;
  for (const char *name : scene.standing) {
    failures += stands(scene, name, "as it is placed") ? 0 : 1;
  }
  g_playing = true;
  failures += stands_for_a_second(pipeline, scene, "in play") ? 0 : 1;
  if (!fall_into_the_water(pipeline)) {
    std::fprintf(stderr, "FAIL: %s: the player does not come back\n",
                 scene.path);
    ++failures;
  } else {
    failures +=
        stands_for_a_second(pipeline, scene, "back from the water") ? 0 : 1;
  }
  // Stop: end play before the next load replaces the world.
  g_playing = false;
  return failures + (frame(pipeline) ? 0 : 1);
}

/// Runs every scene's checks in one headless engine; the number that failed.
int check_scenes() noexcept {
  engine::runtime::EditorBridge bridge{};
  bridge.set_world = &capture_world;
  bridge.is_playing = &bridge_is_playing;
  bridge.is_paused = &bridge_is_paused;
  engine::runtime::set_editor_bridge(&bridge);
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  int failures = 1;
  if (engine::bootstrap(config)) {
    {
      engine::EnginePipeline pipeline;
      if (pipeline.initialize(0U) && (g_world != nullptr)) {
        failures = 0;
        for (const Scene &scene : kScenes) {
          failures += check_scene(pipeline, scene);
        }
      }
      pipeline.teardown();
    }
    engine::shutdown();
  }
  engine::runtime::set_editor_bridge(nullptr);
  g_world = nullptr;
  return failures;
}

} // namespace

int main() {
  constexpr const char *kProfile = "scene_footing_profile";
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: could not find the sample\n");
    return 1;
  }
  // The scenes' controller script keeps a best time in the per-user folder.
  engine::tests::UserDataFolder profile;
  if (!profile.use_empty(kProfile)) {
    std::fprintf(stderr, "FAIL: could not prepare the run's files\n");
    return 1;
  }
  const int failures = check_scenes();
  std::error_code ec{};
  std::filesystem::remove_all(kProfile, ec);
  if (failures != 0) {
    std::fprintf(stderr, "scene_footing_test: %d failure(s)\n", failures);
    return 10;
  }
  std::printf("scene_footing_test: all checks passed\n");
  return 0;
}

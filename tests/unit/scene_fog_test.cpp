// Pins the scene fog rules (scene_fog.h) and their ingress:
//
// - a Fog stands for the renderer's distance and height fog settings
//   field for field, its mode for the DistanceFogMode of the same value;
// - the scene's fog is the World's first Fog, and a World without one has
//   none, which the renderer draws as no fog;
// - the World and the scene reader refuse a Fog with an unknown mode, a
//   negative density, an end before its start or a colour outside [0, 1],
//   and the reader's refusal leaves the World as it was;
// - r_fog_source parses "cvars" and "off" and takes anything else as the
//   scene.

#include "../test_harness.h"

#include "engine/renderer/render_settings.h"
#include "engine/runtime/scene_fog.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <cstring>
#include <memory>
#include <new>

namespace {

namespace rt = engine::runtime;
namespace rd = engine::renderer;

engine::tests::TestContext g_tests;

rt::FogComponent linear_fog() {
  rt::FogComponent fog{};
  fog.distanceMode = 1U;
  fog.distanceStart = 10.0F;
  fog.distanceEnd = 40.0F;
  fog.distanceDensity = 0.25F;
  fog.color = engine::math::Vec3(0.25F, 0.5F, 1.0F);
  fog.heightFog = true;
  fog.heightBase = -3.0F;
  fog.heightDensity = 0.5F;
  fog.heightFalloff = 2.0F;
  return fog;
}

void check_settings() {
  const rd::SceneFog settings = rt::scene_fog_settings(linear_fog());
  g_tests.check(settings.distance.mode == rd::DistanceFogMode::Linear,
                "mode 1 is linear fog");
  g_tests.check((settings.distance.start == 10.0F) &&
                    (settings.distance.end == 40.0F) &&
                    (settings.distance.density == 0.25F),
                "the distance fog's range and density carry over");
  g_tests.check((settings.distance.color.x == 0.25F) &&
                    (settings.distance.color.y == 0.5F) &&
                    (settings.distance.color.z == 1.0F),
                "the colour carries over");
  g_tests.check(settings.height.enabled && (settings.height.baseHeight == -3.0F) &&
                    (settings.height.density == 0.5F) &&
                    (settings.height.falloff == 2.0F),
                "the height fog carries over");
  rt::FogComponent none{};
  none.distanceMode = 0U;
  g_tests.check(rt::scene_fog_settings(none).distance.mode ==
                    rd::DistanceFogMode::Off,
                "mode 0 is no distance fog");
  none.distanceMode = 3U;
  g_tests.check(rt::scene_fog_settings(none).distance.mode ==
                    rd::DistanceFogMode::Exp2,
                "mode 3 is exponential squared");
}

void check_first_fog() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  g_tests.check(world != nullptr, "a World");
  if (world == nullptr) {
    return;
  }
  rd::SceneFog found{};
  found.distance.start = 99.0F;
  g_tests.check(!rt::find_scene_fog(*world, &found) &&
                    (found.distance.start == 99.0F),
                "a World without a Fog has no fog and leaves out unchanged");
  const rt::Entity first = world->create_entity();
  const rt::Entity second = world->create_entity();
  rt::FogComponent other{};
  other.distanceStart = 5.0F;
  g_tests.check(world->add_fog(first, linear_fog()) &&
                    world->add_fog(second, other),
                "two Fogs are stored");
  g_tests.check(rt::find_scene_fog(*world, &found) &&
                    (found.distance.start == 10.0F),
                "the first Fog is the scene's");
  g_tests.check(world->remove_fog(first) &&
                    rt::find_scene_fog(*world, &found) &&
                    (found.distance.start == 5.0F),
                "with the first gone, the next one is");
}

void check_refusals() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  g_tests.check(world != nullptr, "a World for the refusals");
  if (world == nullptr) {
    return;
  }
  const rt::Entity entity = world->create_entity();
  rt::FogComponent fog{};
  fog.distanceMode = rt::kFogDistanceModeCount;
  g_tests.check(!world->add_fog(entity, fog),
                "the World refuses a mode this build does not know");
  fog = rt::FogComponent{};
  fog.distanceDensity = -0.5F;
  g_tests.check(!world->add_fog(entity, fog),
                "the World refuses a negative density");
  fog = rt::FogComponent{};
  fog.distanceStart = 50.0F;
  fog.distanceEnd = 20.0F;
  g_tests.check(!world->add_fog(entity, fog),
                "the World refuses an end before its start");
  fog = rt::FogComponent{};
  fog.color = engine::math::Vec3(2.0F, 0.0F, 0.0F);
  g_tests.check(!world->add_fog(entity, fog),
                "the World refuses a colour past 1");
  g_tests.check(world->get_fog_ptr(entity) == nullptr,
                "a refused Fog is not stored");

  std::unique_ptr<rt::World> loaded(new (std::nothrow) rt::World());
  if (loaded != nullptr) {
    const rt::Entity keep = loaded->create_entity();
    const char *scene =
        "{\"version\":6,\"entities\":[{\"persistentId\":7,\"components\":"
        "{\"Fog\":{\"distanceMode\":9}}}]}";
    g_tests.check(!rt::load_scene(*loaded, scene, std::strlen(scene)) &&
                      loaded->is_alive(keep),
                  "the reader refuses an unknown mode and keeps the World");
  }
}

void check_fog_source() {
  g_tests.check(rd::parse_fog_source("cvars") == rd::FogSource::Cvars,
                "\"cvars\" names the cvars");
  g_tests.check(rd::parse_fog_source("off") == rd::FogSource::Off,
                "\"off\" names none");
  g_tests.check((rd::parse_fog_source("scene") == rd::FogSource::Scene) &&
                    (rd::parse_fog_source("") == rd::FogSource::Scene) &&
                    (rd::parse_fog_source(nullptr) == rd::FogSource::Scene),
                "anything else is the scene");
}

} // namespace

int main() {
  check_settings();
  check_first_fog();
  check_refusals();
  check_fog_source();
  return g_tests.finish("scene_fog_test");
}

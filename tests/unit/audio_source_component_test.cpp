// Pins the AudioSource component's ingress (#162): the World refuses a
// setting out of range or a bus this build does not know and keeps what
// it had, and a scene whose AudioSource is malformed is refused whole,
// while one that leaves fields out loads them at their defaults. The
// round trip of every field through the scene and prefab codecs is
// engine_unit_component_registry's.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

namespace {

using engine::runtime::AudioSourceComponent;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;

engine::tests::TestContext g_tests;

void check_world_refuses_out_of_range(World &world) {
  const Entity entity = world.create_scene_object();
  AudioSourceComponent kept{};
  kept.volume = 0.5F;
  g_tests.check((entity != kInvalidEntity) &&
                    world.add_audio_source(entity, kept),
                "a valid source is added");
  const float nan = std::numeric_limits<float>::quiet_NaN();
  AudioSourceComponent bad[7] = {};
  bad[0].bus = 3U;
  bad[1].volume = -0.1F;
  bad[2].volume = 4.5F;
  bad[3].pitch = 0.0F;
  bad[4].minDistance = 0.0F;
  bad[5].rolloff = -1.0F;
  bad[6].volume = nan;
  for (const AudioSourceComponent &candidate : bad) {
    g_tests.check(!world.add_audio_source(entity, candidate),
                  "an out-of-range setting or unknown bus is refused");
  }
  AudioSourceComponent after{};
  g_tests.check(world.get_audio_source(entity, &after) &&
                    (after.volume == 0.5F) && (after.bus == 2U),
                "a refused add leaves the source as it was");
}

/// A one-entity scene whose AudioSource holds `fields`.
std::string scene_with(const char *fields) {
  return std::string("{\"version\":6,\"entities\":[{\"persistentId\":1,"
                     "\"components\":{\"AudioSource\":{") +
         fields + "}}}]}";
}

bool loads(World &world, const char *fields) {
  const std::string scene = scene_with(fields);
  return engine::runtime::load_scene(world, scene.c_str(), scene.size());
}

void check_scene_ingress(World &world) {
  g_tests.check(loads(world, ""), "an AudioSource with no fields loads");
  AudioSourceComponent loaded{};
  const Entity first = world.find_entity_by_persistent_id(1U);
  g_tests.check(world.get_audio_source(first, &loaded) &&
                    (loaded.bus == 2U) && (loaded.volume == 1.0F) &&
                    loaded.enabled && loaded.playOnStart && !loaded.loop &&
                    loaded.spatial && (loaded.minDistance == 8.0F),
                "absent fields take their defaults");
  const char *const kRefused[] = {
      "\"bus\":3",          "\"bus\":-1",       "\"bus\":\"Sfx\"",
      "\"volume\":9",       "\"volume\":\"x\"", "\"pitch\":0",
      "\"rolloff\":-2",     "\"loop\":1",       "\"sound\":5",
      "\"sound\":\"nope\"",
  };
  for (const char *fields : kRefused) {
    char what[96] = {};
    std::snprintf(what, sizeof(what), "a scene with %s is refused", fields);
    g_tests.check(!loads(world, fields), what);
  }
  g_tests.check(world.find_entity_by_persistent_id(1U) == first,
                "a refused load leaves the loaded scene in place");
}

} // namespace

int main() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 2;
  }
  check_world_refuses_out_of_range(*world);
  check_scene_ingress(*world);
  return g_tests.finish("audio_source_component");
}

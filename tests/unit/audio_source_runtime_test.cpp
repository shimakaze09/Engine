// Verifies runtime::AudioSources (#162) on the null audio device, against
// a World and a catalog naming one sound:
// - an enabled source that plays on start sounds after one update, and a
//   second update starts no second voice;
// - a spatial source follows its entity: moved far from the listener it
//   is quieter;
// - disabling it, removing its component, destroying its entity, changing
//   its sound, replacing the World's content and clear() each stop it;
// - a source that does not play on start, or a one-shot that ended, does
//   not start again;
// - a source whose sound names nothing catalogued stays silent.

#include "engine/runtime/audio_sources.h"

#include <cstdio>
#include <filesystem>
#include <memory>
#include <new>
#include <system_error>

#include "../test_harness.h"
#include "audio_diagnostics.h"
#include "engine/core/vfs.h"
#include "engine/runtime/scene_serializer.h"
#include "wav_fixture.h"

namespace {

using engine::runtime::AudioSourceComponent;
using engine::runtime::AudioSources;
using engine::runtime::Entity;
using engine::runtime::World;

engine::tests::TestContext g_tests;

const engine::core::AssetRef kLevelRef{
    engine::core::AssetGuid{0x1111222233334444ULL, 0x5555666677778888ULL}, 0U};
const engine::core::AssetRef kOtherRef{
    engine::core::AssetGuid{0x1111222233334444ULL, 0x9999aaaabbbbccccULL}, 0U};
const engine::core::AssetRef kMissingRef{
    engine::core::AssetGuid{0xdeaddeaddeaddeadULL, 0x0000000000000001ULL}, 0U};

/// The peak of the next 10 ms the null device mixes.
float next_peak() noexcept {
  float peak = -1.0F;
  return engine::audio::audio_mix_null_device(480U, &peak) ? peak : -1.0F;
}

bool register_sound(engine::content::AssetCatalog *catalog,
                    engine::content::AssetId id, const char *path,
                    const engine::core::AssetRef &ref) {
  engine::content::AssetMetadata record{};
  record.assetId = id;
  record.typeTag = engine::content::AssetTypeTag::Audio;
  record.ref = ref;
  engine::content::write_metadata_path(&record.filePath, path);
  return engine::content::register_asset_metadata(catalog, record);
}

/// One update after the World's transforms are composed, as the pipeline
/// runs it, then a mix.
float update_and_mix(AudioSources &sources, World &world,
                     const engine::content::AssetCatalog *catalog) {
  static_cast<void>(world.update_transforms(0.0F));
  sources.update(world, catalog);
  engine::audio::update_audio();
  return next_peak();
}

Entity make_source(World &world, const AudioSourceComponent &source,
                   const engine::math::Vec3 &position) {
  engine::runtime::Transform transform{};
  transform.position = position;
  const Entity entity = world.create_scene_object(transform);
  return world.add_audio_source(entity, source) ? entity
                                                : engine::runtime::kInvalidEntity;
}

AudioSourceComponent looping(const engine::core::AssetRef &ref) {
  AudioSourceComponent source{};
  source.soundRef = ref;
  source.loop = true;
  source.spatial = false;
  return source;
}

void check_lifecycle(World &world, const engine::content::AssetCatalog *catalog) {
  AudioSources sources{};
  const Entity entity =
      make_source(world, looping(kLevelRef), engine::math::Vec3());
  g_tests.check(update_and_mix(sources, world, catalog) > 0.1F,
                "an enabled source that plays on start sounds");
  const engine::audio::VoiceHandle first = sources.voice_of(entity);
  const float one = update_and_mix(sources, world, catalog);
  g_tests.check((sources.voice_of(entity) == first) && (one > 0.1F),
                "a second update starts no second voice");

  AudioSourceComponent source{};
  static_cast<void>(world.get_audio_source(entity, &source));
  source.enabled = false;
  static_cast<void>(world.add_audio_source(entity, source));
  g_tests.check(update_and_mix(sources, world, catalog) == 0.0F,
                "disabling a source silences it");
  source.enabled = true;
  static_cast<void>(world.add_audio_source(entity, source));
  g_tests.check(update_and_mix(sources, world, catalog) > 0.1F,
                "enabling it again starts it again");

  source.soundRef = kOtherRef;
  static_cast<void>(world.add_audio_source(entity, source));
  static_cast<void>(update_and_mix(sources, world, catalog));
  g_tests.check(!engine::audio::voice_active(first) &&
                    engine::audio::voice_active(sources.voice_of(entity)),
                "changing the sound stops the old voice and starts the new");

  static_cast<void>(world.remove_audio_source(entity));
  g_tests.check(update_and_mix(sources, world, catalog) == 0.0F,
                "removing the component silences it");
  static_cast<void>(world.add_audio_source(entity, looping(kLevelRef)));
  static_cast<void>(update_and_mix(sources, world, catalog));
  static_cast<void>(world.destroy_entity(entity));
  g_tests.check(update_and_mix(sources, world, catalog) == 0.0F,
                "destroying the entity silences it");

  static_cast<void>(make_source(world, looping(kLevelRef), engine::math::Vec3()));
  static_cast<void>(update_and_mix(sources, world, catalog));
  engine::runtime::reset_world(world);
  g_tests.check(update_and_mix(sources, world, catalog) == 0.0F,
                "replacing the World's content silences its sources");
  static_cast<void>(make_source(world, looping(kLevelRef), engine::math::Vec3()));
  static_cast<void>(update_and_mix(sources, world, catalog));
  sources.clear();
  g_tests.check(next_peak() == 0.0F, "clear silences every source");
  engine::runtime::reset_world(world);
}

void check_spatial(World &world, const engine::content::AssetCatalog *catalog) {
  AudioSources sources{};
  engine::audio::set_listener(engine::math::Vec3(),
                              engine::math::Vec3(0.0F, 0.0F, -1.0F),
                              engine::math::Vec3(0.0F, 1.0F, 0.0F));
  AudioSourceComponent spatial = looping(kLevelRef);
  spatial.spatial = true;
  spatial.minDistance = 1.0F;
  const Entity entity =
      make_source(world, spatial, engine::math::Vec3(0.0F, 0.0F, -1.0F));
  static_cast<void>(update_and_mix(sources, world, catalog));
  const float near = update_and_mix(sources, world, catalog);
  engine::runtime::Transform moved{};
  static_cast<void>(world.get_transform(entity, &moved));
  moved.position = engine::math::Vec3(0.0F, 0.0F, -64.0F);
  static_cast<void>(world.add_transform(entity, moved));
  for (int i = 0; i < 10; ++i) {
    static_cast<void>(update_and_mix(sources, world, catalog));
  }
  const float far = update_and_mix(sources, world, catalog);
  char what[96] = {};
  std::snprintf(what, sizeof(what),
                "a spatial source follows its entity (%.4f near, %.4f far)",
                static_cast<double>(near), static_cast<double>(far));
  g_tests.check((near > 0.1F) && (far < (0.25F * near)), what);
  sources.clear();
  engine::runtime::reset_world(world);
}

void check_not_restarted(World &world,
                         const engine::content::AssetCatalog *catalog) {
  AudioSources sources{};
  AudioSourceComponent idle = looping(kLevelRef);
  idle.playOnStart = false;
  static_cast<void>(make_source(world, idle, engine::math::Vec3()));
  g_tests.check(update_and_mix(sources, world, catalog) == 0.0F,
                "a source that does not play on start stays silent");
  engine::runtime::reset_world(world);

  AudioSourceComponent once = looping(kLevelRef);
  once.loop = false;
  const Entity entity = make_source(world, once, engine::math::Vec3());
  for (int i = 0; i < 50; ++i) {
    static_cast<void>(update_and_mix(sources, world, catalog));
  }
  g_tests.check((update_and_mix(sources, world, catalog) == 0.0F) &&
                    !engine::audio::voice_active(sources.voice_of(entity)),
                "a one-shot that ended does not start again");
  engine::runtime::reset_world(world);

  static_cast<void>(
      make_source(world, looping(kMissingRef), engine::math::Vec3()));
  g_tests.check(update_and_mix(sources, world, catalog) == 0.0F,
                "a source whose sound names nothing catalogued is silent");
  sources.clear();
  engine::runtime::reset_world(world);
}

} // namespace

int main() {
  namespace fs = std::filesystem;
  std::error_code ec{};
  const fs::path scratch = fs::current_path(ec) / "engine_audio_source_test";
  fs::remove_all(scratch, ec);
  fs::create_directories(scratch, ec);
  engine::audio::AudioConfig config{};
  config.nullDevice = true;
  std::unique_ptr<World> world(new (std::nothrow) World());
  std::unique_ptr<engine::content::AssetCatalog> catalog(
      new (std::nothrow) engine::content::AssetCatalog());
  // 0.2 s of a constant level, so a mix's peak is exact.
  if (ec || (world == nullptr) || (catalog == nullptr) ||
      !write_wav(scratch / "level.wav", 4410U, 4410U * 2U, 8000) ||
      !write_wav(scratch / "other.wav", 4410U, 4410U * 2U, 8000) ||
      !engine::core::initialize_vfs() ||
      !engine::core::mount("sounds", scratch.string().c_str()) ||
      !register_sound(catalog.get(), 7001U, "sounds/level.wav", kLevelRef) ||
      !register_sound(catalog.get(), 7002U, "sounds/other.wav", kOtherRef) ||
      !engine::audio::initialize_audio(config)) {
    std::fprintf(stderr, "the null-device fixture could not be set up\n");
    return 1;
  }
  check_lifecycle(*world, catalog.get());
  check_spatial(*world, catalog.get());
  check_not_restarted(*world, catalog.get());
  engine::audio::unload_all_sounds();
  engine::audio::shutdown_audio();
  engine::core::shutdown_vfs();
  fs::remove_all(scratch, ec);
  return g_tests.finish("audio_source_runtime");
}

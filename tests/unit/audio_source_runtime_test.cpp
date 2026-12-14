// Verifies runtime::AudioSources (#162) on the null audio device, against
// a World and a catalog naming one sound:
// - an enabled source that plays on start sounds after one update, and a
//   second update starts no second voice;
// - a spatial source follows its entity: moved far from the listener it
//   is quieter;
// - a playing source follows its component's volume, as a script's write
//   through a component view changes it: a quarter of the volume plays a
//   quarter of the level, on the voice it had;
// - disabling it, removing its component, destroying its entity, changing
//   its sound, replacing the World's content and clear() each stop it;
// - a source that does not play on start, or a one-shot that ended, does
//   not start again;
// - a source whose sound names nothing catalogued stays silent;
// - a command plays a source whatever playOnStart says, restarts a
//   one-shot that ended, and plays a sound changed before the update; Stop
//   holds even a play-on-start source silent, from before its first
//   update too; Pause keeps its voice, or holds back a start still to
//   come, and Resume continues it, and a Play while paused starts it
//   unpaused; a source disabled before the update
//   drops what was asked of it; an entity with no source refuses;
// - a sound whose file changes reloads: a source playing it starts again
//   on the new sound, a paused one when it resumes, and the catalog
//   records one reload of the asset.

#include "engine/runtime/audio_sources.h"

#include <chrono>
#include <cmath>
#include <cstdint>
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
const engine::core::AssetRef kReloadRef{
    engine::core::AssetGuid{0x1111222233334444ULL, 0xddddeeeeffff0000ULL}, 0U};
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
  static_cast<void>(world.update_transforms_range(0U, world.transform_count()));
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

void check_volume_follows(World &world,
                          const engine::content::AssetCatalog *catalog) {
  AudioSources sources{};
  const Entity entity =
      make_source(world, looping(kLevelRef), engine::math::Vec3());
  static_cast<void>(update_and_mix(sources, world, catalog));
  const float full = update_and_mix(sources, world, catalog);
  const engine::audio::VoiceHandle voice = sources.voice_of(entity);
  AudioSourceComponent quieter{};
  static_cast<void>(world.get_audio_source(entity, &quieter));
  quieter.volume = 0.25F;
  static_cast<void>(world.add_audio_source(entity, quieter));
  static_cast<void>(update_and_mix(sources, world, catalog));
  const float quarter = update_and_mix(sources, world, catalog);
  char what[112] = {};
  std::snprintf(what, sizeof(what),
                "a playing source follows its volume (%.5f full, %.5f at a "
                "quarter)",
                static_cast<double>(full), static_cast<double>(quarter));
  // The level is constant and the gain exact, so the only error is the
  // mixer's float rounding of one sample, well under 0.1% of full scale.
  g_tests.check((full > 0.1F) && (std::fabs(quarter - (0.25F * full)) <
                                  (0.001F * full)),
                what);
  g_tests.check(sources.voice_of(entity) == voice,
                "a volume change keeps the voice playing");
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

using engine::runtime::AudioSourceCommand;

/// `command` on `entity`, then one update and a mix.
float command_and_mix(AudioSources &sources, World &world,
                      const engine::content::AssetCatalog *catalog,
                      Entity entity, AudioSourceCommand command) {
  g_tests.check(sources.command(world, entity, command),
                "a command on a source is taken");
  return update_and_mix(sources, world, catalog);
}

void check_play_and_stop(World &world,
                         const engine::content::AssetCatalog *catalog) {
  AudioSources sources{};
  const Entity bare = world.create_scene_object(engine::runtime::Transform{});
  g_tests.check(!sources.command(world, bare, AudioSourceCommand::Play) &&
                    !sources.playing(bare),
                "an entity with no source refuses a command");

  AudioSourceComponent idle = looping(kLevelRef);
  idle.playOnStart = false;
  const Entity entity = make_source(world, idle, engine::math::Vec3());
  static_cast<void>(update_and_mix(sources, world, catalog));
  g_tests.check(sources.command(world, entity, AudioSourceCommand::Play) &&
                    sources.playing(entity),
                "a Play reads as playing before the update starts it");
  g_tests.check(update_and_mix(sources, world, catalog) > 0.1F,
                "Play starts a source that does not play on start");
  g_tests.check(command_and_mix(sources, world, catalog, entity,
                                AudioSourceCommand::Stop) == 0.0F,
                "Stop silences it");
  idle.playOnStart = true;
  static_cast<void>(world.add_audio_source(entity, idle));
  for (int i = 0; i < 3; ++i) {
    static_cast<void>(update_and_mix(sources, world, catalog));
  }
  g_tests.check((update_and_mix(sources, world, catalog) == 0.0F) &&
                    !sources.playing(entity),
                "Stop holds a play-on-start source silent until Play");
  engine::runtime::reset_world(world);

  const Entity fresh = make_source(world, looping(kLevelRef), engine::math::Vec3());
  g_tests.check(command_and_mix(sources, world, catalog, fresh,
                                AudioSourceCommand::Stop) == 0.0F,
                "Stop before a source's first update keeps it silent");
  idle = looping(kLevelRef);
  idle.playOnStart = false;
  static_cast<void>(world.add_audio_source(fresh, idle));
  g_tests.check(sources.command(world, fresh, AudioSourceCommand::Play),
                "a Play is taken");
  idle.soundRef = kOtherRef;
  static_cast<void>(world.add_audio_source(fresh, idle));
  static_cast<void>(update_and_mix(sources, world, catalog));
  g_tests.check(engine::audio::voice_active(sources.voice_of(fresh)),
                "a Play survives the sound changing before the update");
  sources.clear();
  engine::runtime::reset_world(world);
}

void check_pause_and_restart(World &world,
                             const engine::content::AssetCatalog *catalog) {
  AudioSources sources{};
  const Entity entity =
      make_source(world, looping(kLevelRef), engine::math::Vec3());
  g_tests.check((command_and_mix(sources, world, catalog, entity,
                                 AudioSourceCommand::Pause) == 0.0F) &&
                    sources.paused(entity) && !sources.playing(entity),
                "Pause before the first update holds its start back");
  g_tests.check(command_and_mix(sources, world, catalog, entity,
                                AudioSourceCommand::Resume) > 0.1F,
                "Resume starts a source whose start was held");
  const engine::audio::VoiceHandle held = sources.voice_of(entity);
  // The mixer renders a block ahead, so a pause is heard from the block
  // after the one already rendered.
  static_cast<void>(command_and_mix(sources, world, catalog, entity,
                                    AudioSourceCommand::Pause));
  g_tests.check((update_and_mix(sources, world, catalog) == 0.0F) &&
                    engine::audio::voice_active(held) && sources.paused(entity),
                "a paused source keeps its voice and reads as paused");
  static_cast<void>(command_and_mix(sources, world, catalog, entity,
                                    AudioSourceCommand::Resume));
  g_tests.check((update_and_mix(sources, world, catalog) > 0.1F) &&
                    (sources.voice_of(entity) == held) &&
                    sources.playing(entity),
                "Resume continues the same voice");
  g_tests.check((command_and_mix(sources, world, catalog, entity,
                                 AudioSourceCommand::Resume) > 0.1F) &&
                    (sources.voice_of(entity) == held),
                "Resume continues the same voice");
  static_cast<void>(sources.command(world, entity, AudioSourceCommand::Pause));
  g_tests.check((command_and_mix(sources, world, catalog, entity,
                                 AudioSourceCommand::Play) > 0.1F) &&
                    !sources.paused(entity),
                "a Play while paused starts it unpaused");

  AudioSourceComponent source{};
  static_cast<void>(world.get_audio_source(entity, &source));
  static_cast<void>(sources.command(world, entity, AudioSourceCommand::Play));
  source.enabled = false;
  static_cast<void>(world.add_audio_source(entity, source));
  static_cast<void>(update_and_mix(sources, world, catalog));
  source.enabled = true;
  source.playOnStart = false;
  static_cast<void>(world.add_audio_source(entity, source));
  g_tests.check(update_and_mix(sources, world, catalog) == 0.0F,
                "a source disabled before the update drops its Play");
  engine::runtime::reset_world(world);

  AudioSourceComponent once = looping(kLevelRef);
  once.loop = false;
  const Entity shot = make_source(world, once, engine::math::Vec3());
  for (int i = 0; i < 50; ++i) {
    static_cast<void>(update_and_mix(sources, world, catalog));
  }
  g_tests.check(!sources.playing(shot) &&
                    (command_and_mix(sources, world, catalog, shot,
                                     AudioSourceCommand::Play) > 0.1F),
                "Play restarts a one-shot that ended");
  sources.clear();
  engine::runtime::reset_world(world);
}

/// Registers reload.wav as a mount does, its id from its path, rewrites
/// it louder, polls the reloads, and checks what played it starts again
/// on the new decode.
void check_sound_reload(World &world, engine::content::AssetCatalog *catalog,
                        const std::filesystem::path &scratch) {
  constexpr const char *kPath = "sounds/reload.wav";
  const engine::content::AssetId id =
      engine::content::make_asset_id_from_path(kPath);
  g_tests.check(write_wav(scratch / "reload.wav", 4410U, 4410U * 2U, 8000) &&
                    register_sound(catalog, id, kPath, kReloadRef),
                "catalogue a sound under its path's id");
  AudioSources sources{};
  const Entity playing =
      make_source(world, looping(kReloadRef), engine::math::Vec3());
  const float before = update_and_mix(sources, world, catalog);
  AudioSourceComponent held = looping(kReloadRef);
  held.playOnStart = false;
  const Entity paused = make_source(world, held, engine::math::Vec3());
  static_cast<void>(sources.command(world, paused, AudioSourceCommand::Play));
  static_cast<void>(update_and_mix(sources, world, catalog));
  static_cast<void>(sources.command(world, paused, AudioSourceCommand::Pause));
  static_cast<void>(update_and_mix(sources, world, catalog));
  const engine::audio::VoiceHandle oldVoice = sources.voice_of(playing);
  const std::uint32_t generation =
      engine::content::asset_reload_generation(catalog, id);

  // Twice the level, so the restarted voice is told apart by its peak.
  std::error_code ec{};
  const bool rewritten =
      write_wav(scratch / "reload.wav", 4410U, 4410U * 2U, 16000);
  const auto stamp =
      std::filesystem::last_write_time(scratch / "reload.wav", ec);
  std::filesystem::last_write_time(scratch / "reload.wav",
                                   stamp + std::chrono::seconds(2), ec);
  g_tests.check(rewritten && !ec &&
                    (engine::runtime::poll_sound_reloads(sources, catalog) == 1U),
                "an edited sound reloads");
  g_tests.check(engine::content::asset_reload_generation(catalog, id) ==
                    (generation + 1U),
                "the catalog records exactly one reload of the sound");
  const float after = update_and_mix(sources, world, catalog);
  g_tests.check(!engine::audio::voice_active(oldVoice) &&
                    engine::audio::voice_active(sources.voice_of(playing)) &&
                    (after > (1.8F * before)),
                "a playing source starts again on the new sound");
  static_cast<void>(sources.command(world, playing, AudioSourceCommand::Stop));
  g_tests.check(sources.paused(paused) &&
                    (update_and_mix(sources, world, catalog) == 0.0F),
                "a paused source stays paused through the reload");
  g_tests.check(command_and_mix(sources, world, catalog, paused,
                                AudioSourceCommand::Resume) > (1.8F * before),
                "a paused source resumes on the new sound");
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
  check_volume_follows(*world, catalog.get());
  check_not_restarted(*world, catalog.get());
  check_play_and_stop(*world, catalog.get());
  check_pause_and_restart(*world, catalog.get());
  check_sound_reload(*world, catalog.get(), scratch);
  engine::audio::unload_all_sounds();
  engine::audio::shutdown_audio();
  engine::core::shutdown_vfs();
  fs::remove_all(scratch, ec);
  return g_tests.finish("audio_source_runtime");
}

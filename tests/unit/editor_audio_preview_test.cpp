// Verifies the editor's sound preview on the null audio device, against a
// catalog the editor asset service publishes:
// - Preview plays the source's sound, flat, and reports its entity; Stop
//   silences it and releases the sound;
// - the preview stops once its entity is not the one selected, or once a
//   run plays, and a one-shot that ended reads as stopped;
// - a sound that names nothing catalogued does not start, and the
//   previous preview has stopped;
// - audio_preview <id> previews the editor World's entity and returns
//   true; audio_preview <id> false stops it; an id with no source, and
//   any preview while a run plays, are refused;
// - a sound asset plays once by its path, until another asset is selected
//   or a run plays, and sound_preview <path> does the same for an agent.

#include "editor_audio_preview.h"

#include "audio_diagnostics.h"
#include "editor_session.h"
#include "engine/audio/audio.h"
#include "engine/content/asset_catalog.h"
#include "engine/core/console.h"
#include "engine/core/vfs.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/service_registry.h"

#include "../test_harness.h"
#include "wav_fixture.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <system_error>

namespace {

namespace ed = engine::editor;
namespace rt = engine::runtime;

engine::tests::TestContext g_tests;

const engine::core::AssetRef kLevelRef{
    engine::core::AssetGuid{0x1111222233334444ULL, 0x5555666677778888ULL}, 0U};
const engine::core::AssetRef kMissingRef{
    engine::core::AssetGuid{0xdeaddeaddeaddeadULL, 0x0000000000000001ULL}, 0U};

/// The peak of the next 10 ms; the mixer renders a block ahead, so a
/// change is heard from the block after the one already rendered.
float peak_after_a_block() noexcept {
  float peak = -1.0F;
  static_cast<void>(engine::audio::audio_mix_null_device(480U, &peak));
  engine::audio::update_audio();
  return engine::audio::audio_mix_null_device(480U, &peak) ? peak : -1.0F;
}

rt::AudioSourceComponent looping(const engine::core::AssetRef &ref) {
  rt::AudioSourceComponent source{};
  source.soundRef = ref;
  source.loop = true;
  return source;
}

void check_preview(rt::World &world) {
  const std::size_t soundsBefore = engine::audio::audio_loaded_sound_count();
  const rt::Entity first = world.create_scene_object();
  const rt::Entity second = world.create_scene_object();
  g_tests.check(ed::start_audio_preview(first, looping(kLevelRef)) &&
                    (ed::audio_preview_entity() == first) &&
                    (peak_after_a_block() > 0.1F),
                "Preview plays the source's sound for its entity");
  ed::update_audio_preview(first, true);
  g_tests.check(ed::audio_preview_entity() == first,
                "the preview plays on while its entity stays selected");
  ed::stop_audio_preview();
  g_tests.check((ed::audio_preview_entity() == rt::kInvalidEntity) &&
                    (peak_after_a_block() == 0.0F) &&
                    (engine::audio::audio_loaded_sound_count() == soundsBefore),
                "Stop silences it and releases its sound");

  static_cast<void>(ed::start_audio_preview(first, looping(kLevelRef)));
  ed::update_audio_preview(second, true);
  g_tests.check(ed::audio_preview_entity() == rt::kInvalidEntity,
                "selecting another entity stops the preview");
  static_cast<void>(ed::start_audio_preview(first, looping(kLevelRef)));
  ed::update_audio_preview(first, false);
  g_tests.check(ed::audio_preview_entity() == rt::kInvalidEntity,
                "a run starting stops the preview");

  static_cast<void>(ed::start_audio_preview(first, looping(kLevelRef)));
  g_tests.check(!ed::start_audio_preview(second, looping(kMissingRef)) &&
                    (ed::audio_preview_entity() == rt::kInvalidEntity),
                "a sound naming nothing catalogued does not start, and the "
                "previous preview has stopped");

  rt::AudioSourceComponent once = looping(kLevelRef);
  once.loop = false;
  static_cast<void>(ed::start_audio_preview(first, once));
  for (int i = 0; i < 30; ++i) {
    static_cast<void>(peak_after_a_block());
  }
  g_tests.check((ed::audio_preview_entity() == rt::kInvalidEntity) &&
                    (engine::audio::audio_loaded_sound_count() == soundsBefore),
                "a one-shot that ended reads as stopped, its sound released");
  static_cast<void>(world.destroy_entity(first));
  static_cast<void>(world.destroy_entity(second));
}

/// A sound asset's own preview, `selected` standing for the asset chosen in
/// the Assets panel.
void check_sound_asset() {
  constexpr const char *kLevel = "sounds/level.wav";
  constexpr const char *kChosen = "C:/project/sounds/level.wav";
  const std::size_t soundsBefore = engine::audio::audio_loaded_sound_count();
  std::snprintf(ed::editor_session().selectedAssetPath,
                sizeof(ed::editor_session().selectedAssetPath), "%s", kChosen);
  g_tests.check(ed::start_sound_preview(kLevel) &&
                    (std::strcmp(ed::sound_preview_path(), kLevel) == 0) &&
                    (ed::audio_preview_entity() == rt::kInvalidEntity) &&
                    (peak_after_a_block() > 0.1F),
                "a sound asset plays by its path, and no entity's does");
  ed::update_audio_preview(rt::kInvalidEntity, true, kChosen);
  g_tests.check(std::strcmp(ed::sound_preview_path(), kLevel) == 0,
                "it plays on while it stays the asset selected");
  for (int i = 0; i < 30; ++i) {
    static_cast<void>(peak_after_a_block());
  }
  g_tests.check((ed::sound_preview_path()[0] == '\0') &&
                    (engine::audio::audio_loaded_sound_count() == soundsBefore),
                "it plays once, and then its sound is released");

  static_cast<void>(ed::start_sound_preview(kLevel));
  ed::update_audio_preview(rt::kInvalidEntity, true, "C:/project/other.wav");
  g_tests.check(ed::sound_preview_path()[0] == '\0',
                "selecting another asset stops it");
  static_cast<void>(ed::start_sound_preview(kLevel));
  ed::update_audio_preview(rt::kInvalidEntity, false, kChosen);
  g_tests.check(ed::sound_preview_path()[0] == '\0', "and so does a run");
  g_tests.check(!ed::start_sound_preview("sounds/missing.wav") &&
                    !ed::start_sound_preview("") &&
                    !ed::start_sound_preview(std::string(600U, 'a').c_str()) &&
                    (ed::sound_preview_path()[0] == '\0'),
                "a sound that is not there, or whose path does not fit, does "
                "not start");
  ed::editor_session().selectedAssetPath[0] = '\0';
}

/// Runs `line` and returns its result.
engine::core::ConsoleResult run(const char *line) noexcept {
  engine::core::ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line, &result));
  return result;
}

void check_command(rt::World &world) {
  const rt::Entity source = world.create_scene_object();
  const rt::Entity bare = world.create_scene_object();
  static_cast<void>(world.add_audio_source(source, looping(kLevelRef)));
  ed::editor_session().world = &world;
  char line[64] = {};
  std::snprintf(line, sizeof(line), "audio_preview %u",
                static_cast<unsigned>(world.persistent_id(source)));
  const engine::core::ConsoleResult played = run(line);
  g_tests.check(played.ok && played.boolean &&
                    (ed::audio_preview_entity() == source),
                "audio_preview <id> previews the entity's source");
  std::snprintf(line, sizeof(line), "audio_preview %u false",
                static_cast<unsigned>(world.persistent_id(source)));
  const engine::core::ConsoleResult stopped = run(line);
  g_tests.check(stopped.ok && !stopped.boolean &&
                    (ed::audio_preview_entity() == rt::kInvalidEntity),
                "audio_preview <id> false stops it");
  std::snprintf(line, sizeof(line), "audio_preview %u",
                static_cast<unsigned>(world.persistent_id(bare)));
  g_tests.check(!run(line).ok, "an entity with no source is refused");
  ed::editor_session().playState = ed::PlayState::Playing;
  std::snprintf(line, sizeof(line), "audio_preview %u",
                static_cast<unsigned>(world.persistent_id(source)));
  g_tests.check(!run(line).ok &&
                    (ed::audio_preview_entity() == rt::kInvalidEntity),
                "no preview starts while a run plays");
  g_tests.check(!run("sound_preview sounds/level.wav").ok &&
                    (ed::sound_preview_path()[0] == '\0'),
                "nor does a sound asset's");
  ed::editor_session().playState = ed::PlayState::Stopped;
  ed::editor_session().world = nullptr;
}

void check_sound_command(rt::World &world) {
  ed::editor_session().world = &world;
  const engine::core::ConsoleResult played =
      run("sound_preview sounds/level.wav");
  g_tests.check(
      played.ok && played.boolean &&
          (std::strcmp(ed::sound_preview_path(), "sounds/level.wav") == 0),
      "sound_preview <path> plays a sound asset");
  const engine::core::ConsoleResult stopped =
      run("sound_preview sounds/level.wav false");
  g_tests.check(stopped.ok && !stopped.boolean &&
                    (ed::sound_preview_path()[0] == '\0'),
                "sound_preview <path> false stops it");
  g_tests.check(!run("sound_preview sounds/missing.wav").ok,
                "a sound that is not there is refused");
  ed::editor_session().world = nullptr;
}

} // namespace

int main() {
  namespace fs = std::filesystem;
  std::error_code ec{};
  const fs::path scratch = fs::current_path(ec) / "editor_audio_preview_test";
  fs::remove_all(scratch, ec);
  fs::create_directories(scratch, ec);
  engine::audio::AudioConfig config{};
  config.nullDevice = true;
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  std::unique_ptr<engine::content::AssetCatalog> catalog(
      new (std::nothrow) engine::content::AssetCatalog());
  engine::content::AssetMetadata record{};
  record.assetId = 7301U;
  record.typeTag = engine::content::AssetTypeTag::Audio;
  record.ref = kLevelRef;
  engine::content::write_metadata_path(&record.filePath, "sounds/level.wav");
  // 0.2 s of a constant level, so a mix's peak is exact.
  if (ec || (world == nullptr) || (catalog == nullptr) ||
      !write_wav(scratch / "level.wav", 4410U, 4410U * 2U, 8000) ||
      !engine::core::initialize_vfs() || !engine::core::initialize_console() ||
      !engine::core::mount("sounds", scratch.string().c_str()) ||
      !engine::content::register_asset_metadata(catalog.get(), record) ||
      !engine::audio::initialize_audio(config) ||
      !ed::register_audio_preview_command()) {
    std::fprintf(stderr, "the fixture could not be set up\n");
    return 1;
  }
  rt::EngineAssetDatabaseService service{};
  service.catalog = catalog.get();
  rt::set_editor_asset_service(&service);
  check_preview(*world);
  check_sound_asset();
  check_command(*world);
  check_sound_command(*world);
  ed::stop_audio_preview();
  rt::set_editor_asset_service(nullptr);
  engine::audio::unload_all_sounds();
  engine::audio::shutdown_audio();
  engine::core::shutdown_console();
  engine::core::shutdown_vfs();
  fs::remove_all(scratch, ec);
  return g_tests.finish("editor_audio_preview");
}

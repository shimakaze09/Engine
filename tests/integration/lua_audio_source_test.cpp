// Drives an authored AudioSource from Lua through the production bridge
// (#162): with the run's AudioSources bound, engine.play_audio_source
// starts a source that does not play on start (is_audio_source_playing
// reads true at once, and the next update starts its voice),
// pause_audio_source holds it, pause_audio_source(e, false) resumes it and
// stop_audio_source silences it. An entity with no source, a non-entity
// argument and a run with no AudioSources bound each refuse, changing
// nothing.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <new>
#include <system_error>

#include "../test_harness.h"
#include "../unit/wav_fixture.h"
#include "engine/audio/audio.h"
#include "engine/content/asset_catalog.h"
#include "engine/core/logging.h"
#include "engine/core/service_locator.h"
#include "engine/core/vfs.h"
#include "engine/runtime/audio_sources.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"
#include "scripting_test_hooks.h"

namespace {

namespace sc = engine::scripting;
namespace rt = engine::runtime;

constexpr const char *kScriptPath = "lua_audio_source_test.lua";

const engine::core::AssetRef kHumRef{
    engine::core::AssetGuid{0x1111222233334444ULL, 0x5555666677778888ULL}, 0U};

constexpr const char *kScript =
    "E = engine.find_entity_by_name('Hum')\n"
    "B = engine.find_entity_by_name('Bare')\n"
    "local function must(ok, what) if not ok then error(what) end end\n"
    "function play() must(engine.play_audio_source(E), 'play refused') end\n"
    "function pause() must(engine.pause_audio_source(E), 'pause refused') end\n"
    "function resume()\n"
    "  must(engine.pause_audio_source(E, false), 'resume refused')\n"
    "end\n"
    "function stop() must(engine.stop_audio_source(E), 'stop refused') end\n"
    "function playing()\n"
    "  must(engine.is_audio_source_playing(E), 'not playing')\n"
    "end\n"
    "function silent()\n"
    "  must(not engine.is_audio_source_playing(E), 'playing')\n"
    "end\n"
    "function refusals()\n"
    "  must(not engine.play_audio_source(B), 'a bare entity took Play')\n"
    "  must(not engine.is_audio_source_playing(B), 'a bare entity plays')\n"
    "  must(not engine.stop_audio_source('x'), 'a string took Stop')\n"
    "end\n"
    "function unbound()\n"
    "  must(not engine.play_audio_source(E), 'Play with no run bound')\n"
    "end\n";

bool write_script() noexcept {
  FILE *f = nullptr;
#ifdef _WIN32
  if ((fopen_s(&f, kScriptPath, "wb") != 0) || (f == nullptr)) {
    return false;
  }
#else
  f = std::fopen(kScriptPath, "wb");
  if (f == nullptr) {
    return false;
  }
#endif
  const std::size_t length = std::strlen(kScript);
  const bool ok = (std::fwrite(kScript, 1U, length, f) == length);
  return (std::fclose(f) == 0) && ok;
}

bool register_hum(engine::content::AssetCatalog *catalog) noexcept {
  engine::content::AssetMetadata record{};
  record.assetId = 7101U;
  record.typeTag = engine::content::AssetTypeTag::Audio;
  record.ref = kHumRef;
  engine::content::write_metadata_path(&record.filePath, "sounds/hum.wav");
  return engine::content::register_asset_metadata(catalog, record);
}

rt::Entity make_hum(rt::World &world) noexcept {
  const rt::Entity entity = world.create_scene_object();
  rt::NameComponent name{};
  std::snprintf(name.name, sizeof(name.name), "%s", "Hum");
  rt::AudioSourceComponent source{};
  source.soundRef = kHumRef;
  source.loop = true;
  source.playOnStart = false;
  source.spatial = false;
  return (world.add_name_component(entity, name) &&
          world.add_audio_source(entity, source))
             ? entity
             : rt::kInvalidEntity;
}

void run(engine::tests::TestContext &ctx, rt::World &world,
         const engine::content::AssetCatalog *catalog, rt::Entity hum) {
  rt::AudioSources sources{};
  rt::bind_audio_sources(&sources);
  sources.update(world, catalog);
  ctx.check(sc::call_script_function("silent"),
            "a source that does not play on start reads as silent");
  ctx.check(sc::call_script_function("play") &&
                sc::call_script_function("playing"),
            "play_audio_source is taken and reads as playing at once");
  sources.update(world, catalog);
  const engine::audio::VoiceHandle voice = sources.voice_of(hum);
  ctx.check(engine::audio::voice_active(voice),
            "the next update starts the source's voice");
  ctx.check(sc::call_script_function("pause") &&
                sc::call_script_function("silent") && sources.paused(hum),
            "pause_audio_source holds it");
  ctx.check(sc::call_script_function("resume") &&
                sc::call_script_function("playing") &&
                (sources.voice_of(hum) == voice),
            "pause_audio_source(e, false) continues the same voice");
  ctx.check(sc::call_script_function("stop") &&
                sc::call_script_function("silent") &&
                !engine::audio::voice_active(voice),
            "stop_audio_source silences it");
  sources.update(world, catalog);
  ctx.check(sc::call_script_function("silent"),
            "a stopped source stays silent across an update");
  ctx.check(sc::call_script_function("refusals"),
            "a bare entity and a non-entity argument refuse");
  sources.clear();
  rt::bind_audio_sources(nullptr);
  ctx.check(sc::call_script_function("unbound"),
            "with no AudioSources bound a command is refused");
}

} // namespace

int main() {
  namespace fs = std::filesystem;
  engine::tests::TestContext ctx;
  std::error_code ec{};
  const fs::path scratch = fs::current_path(ec) / "lua_audio_source_test";
  fs::remove_all(scratch, ec);
  fs::create_directories(scratch, ec);
  engine::audio::AudioConfig config{};
  config.nullDevice = true;
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  std::unique_ptr<engine::content::AssetCatalog> catalog(
      new (std::nothrow) engine::content::AssetCatalog());
  if (ec || (world == nullptr) || (catalog == nullptr) ||
      !engine::core::initialize_logging() ||
      !write_wav(scratch / "hum.wav", 4410U, 4410U * 2U, 8000) ||
      !engine::core::initialize_vfs() ||
      !engine::core::mount("sounds", scratch.string().c_str()) ||
      !register_hum(catalog.get()) ||
      !engine::audio::initialize_audio(config) ||
      !sc::initialize_scripting()) {
    std::fprintf(stderr, "the fixture could not be set up\n");
    return 1;
  }
  engine::core::ServiceLocator serviceLocator{};
  rt::bind_scripting_runtime(world.get(), serviceLocator);
  const rt::Entity hum = make_hum(*world);
  rt::NameComponent bare{};
  std::snprintf(bare.name, sizeof(bare.name), "%s", "Bare");
  ctx.check((hum != rt::kInvalidEntity) &&
                world->add_name_component(world->create_scene_object(), bare),
            "the World holds Hum and Bare");
  ctx.check(write_script() && sc::load_script(kScriptPath),
            "the script loads");
  run(ctx, *world, catalog.get(), hum);

  rt::unbind_scripting_runtime(serviceLocator);
  sc::shutdown_scripting();
  engine::audio::unload_all_sounds();
  engine::audio::shutdown_audio();
  engine::core::shutdown_vfs();
  static_cast<void>(std::remove(kScriptPath));
  fs::remove_all(scratch, ec);
  engine::core::shutdown_logging();
  return ctx.finish("lua_audio_source");
}

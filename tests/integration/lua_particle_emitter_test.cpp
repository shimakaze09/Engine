// Drives an authored Particle Emitter from Lua through the production
// bridge: with a run's services made for its ParticleEmitters,
// engine.play_particle_emitter starts an emitter that does not play on
// start at the next fixed step, particle_emitter_count reads its living
// particles, stop_particle_emitter keeps them while emitting no more, and
// clear_particle_emitter removes them. An entity with no emitter and a
// non-entity argument refuse, and services made for no emitters refuse
// every call, changing nothing.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <system_error>

#include "../test_harness.h"
#include "engine/content/asset_catalog.h"
#include "engine/core/logging.h"
#include "engine/core/service_locator.h"
#include "engine/core/vfs.h"
#include "engine/runtime/particle_emitters.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"
#include "scripting_test_hooks.h"

namespace {

namespace sc = engine::scripting;
namespace rt = engine::runtime;

constexpr const char *kScriptPath = "lua_particle_emitter_test.lua";
/// A power of two, so the emission count over whole steps is exact.
constexpr float kStep = 1.0F / 64.0F;

const engine::core::AssetRef kSparkRef{
    engine::core::AssetGuid{0x2222333344445555ULL, 0x6666777788889999ULL}, 0U};

constexpr const char *kScript =
    "E = engine.find_entity_by_name('Spark')\n"
    "B = engine.find_entity_by_name('Bare')\n"
    "local function must(ok, what) if not ok then error(what) end end\n"
    "function play() must(engine.play_particle_emitter(E), 'play refused') end\n"
    "function stop() must(engine.stop_particle_emitter(E), 'stop refused') end\n"
    "function clear()\n"
    "  must(engine.clear_particle_emitter(E), 'clear refused')\n"
    "end\n"
    "function count_is(n)\n"
    "  local c = engine.particle_emitter_count(E)\n"
    "  must(math.type(c) == 'integer' and c == n,\n"
    "       'count ' .. tostring(c) .. ' is not ' .. tostring(n))\n"
    "end\n"
    "function refusals()\n"
    "  must(not engine.play_particle_emitter(B), 'a bare entity took Play')\n"
    "  must(engine.particle_emitter_count(B) == 0, 'a bare entity counts')\n"
    "  must(not engine.clear_particle_emitter('x'), 'a string took Clear')\n"
    "  must(engine.particle_emitter_count('x') == 0, 'a string counts')\n"
    "end\n"
    "function unbound()\n"
    "  must(not engine.play_particle_emitter(E), 'Play with no emitters')\n"
    "  must(engine.particle_emitter_count(E) == 0, 'a count with none')\n"
    "end\n";

bool write_file(const std::filesystem::path &path, const char *text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !file.fail();
}

bool register_spark(engine::content::AssetCatalog *catalog) noexcept {
  engine::content::AssetMetadata record{};
  record.assetId = 7201U;
  record.typeTag = engine::content::AssetTypeTag::ParticleSystem;
  record.ref = kSparkRef;
  engine::content::write_metadata_path(&record.filePath,
                                       "fx/spark.particles");
  return engine::content::register_asset_metadata(catalog, record);
}

rt::Entity make_spark(rt::World &world) noexcept {
  const rt::Entity entity = world.create_scene_object();
  rt::NameComponent name{};
  std::snprintf(name.name, sizeof(name.name), "%s", "Spark");
  rt::ParticleEmitterComponent emitter{};
  emitter.systemRef = kSparkRef;
  emitter.playOnStart = false;
  return (world.add_name_component(entity, name) &&
          world.add_particle_emitter(entity, emitter))
             ? entity
             : rt::kInvalidEntity;
}

void step(rt::ParticleEmitters &emitters, rt::World &world,
          const engine::content::AssetCatalog *catalog, int steps) {
  static_cast<void>(world.update_transforms_range(0U, world.transform_count()));
  for (int i = 0; i < steps; ++i) {
    emitters.step(world, catalog, kStep);
  }
}

void run(engine::tests::TestContext &ctx, rt::World &world,
         const engine::content::AssetCatalog *catalog,
         engine::core::ServiceLocator &locator) {
  rt::ParticleEmitters emitters{};
  const sc::RuntimeServices services =
      rt::scripting_runtime_services(&emitters);
  rt::bind_scripting_runtime(&world, locator, services);
  step(emitters, world, catalog, 32);
  ctx.check(sc::call_script_function_float("count_is", 0.0F),
            "an emitter that does not play on start has no particles");
  ctx.check(sc::call_script_function("play"), "play_particle_emitter is taken");
  step(emitters, world, catalog, 64);
  // The asset emits 32 a second and its particles outlive the test.
  ctx.check(sc::call_script_function_float("count_is", 32.0F),
            "it emits from the next fixed step, and the count reads it");
  ctx.check(sc::call_script_function("stop"), "stop_particle_emitter is taken");
  step(emitters, world, catalog, 64);
  ctx.check(sc::call_script_function_float("count_is", 32.0F),
            "a stopped emitter keeps its particles and emits no more");
  ctx.check(sc::call_script_function("clear") &&
                sc::call_script_function_float("count_is", 0.0F),
            "clear_particle_emitter removes them at once");
  ctx.check(sc::call_script_function("refusals"),
            "a bare entity and a non-entity argument refuse");
  const sc::RuntimeServices none = rt::scripting_runtime_services(nullptr);
  rt::bind_scripting_runtime(&world, locator, none);
  ctx.check(sc::call_script_function("unbound"),
            "services made for no emitters refuse every call");
  rt::unbind_scripting_runtime(locator);
}

} // namespace

int main() {
  namespace fs = std::filesystem;
  engine::tests::TestContext ctx;
  std::error_code ec{};
  const fs::path scratch = fs::current_path(ec) / "lua_particle_emitter_test";
  fs::remove_all(scratch, ec);
  fs::create_directories(scratch, ec);
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  std::unique_ptr<engine::content::AssetCatalog> catalog(
      new (std::nothrow) engine::content::AssetCatalog());
  if (ec || (world == nullptr) || (catalog == nullptr) ||
      !engine::core::initialize_logging() ||
      !write_file(scratch / "spark.particles",
                  "{\"version\": 1, \"rate\": 32, \"duration\": 100, "
                  "\"lifetime\": [100, 100]}") ||
      !engine::core::initialize_vfs() ||
      !engine::core::mount("fx", scratch.string().c_str()) ||
      !register_spark(catalog.get()) || !sc::initialize_scripting()) {
    std::fprintf(stderr, "the fixture could not be set up\n");
    return 1;
  }
  engine::core::ServiceLocator serviceLocator{};
  rt::bind_scripting_runtime(world.get(), serviceLocator);
  rt::NameComponent bare{};
  std::snprintf(bare.name, sizeof(bare.name), "%s", "Bare");
  ctx.check((make_spark(*world) != rt::kInvalidEntity) &&
                world->add_name_component(world->create_scene_object(), bare),
            "the World holds Spark and Bare");
  ctx.check(write_file(kScriptPath, kScript) && sc::load_script(kScriptPath),
            "the script loads");
  run(ctx, *world, catalog.get(), serviceLocator);

  sc::shutdown_scripting();
  engine::core::shutdown_vfs();
  static_cast<void>(std::remove(kScriptPath));
  fs::remove_all(scratch, ec);
  engine::core::shutdown_logging();
  return ctx.finish("lua_particle_emitter");
}

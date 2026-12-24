// Verifies the script namespace contract through the production loaders:
// every script file runs in a namespace of its own, so a global one
// script defines is invisible to another, while the engine's API is
// shared and read-only, so no script can change it -- by assignment,
// rawset, table.insert or setmetatable -- for itself or any other. A
// script that rebinds an API name rebinds it only for itself. Scripts
// share data on purpose through `shared`. Entity script modules are
// isolated from each other the same way.

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "../test_harness.h"
#include "engine/core/service_locator.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"
#include "scripting_test_hooks.h"

namespace {

namespace sc = engine::scripting;
namespace rt = engine::runtime;

constexpr const char *kFirstPath = "ns_first.lua";
constexpr const char *kSecondPath = "ns_second.lua";
constexpr const char *kRebindPath = "ns_rebind.lua";
constexpr const char *kModuleAPath = "ns_module_a.lua";
constexpr const char *kModuleBPath = "ns_module_b.lua";

bool write_file_at(const char *path, const char *contents) noexcept {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t length = std::strlen(contents);
  const bool ok = std::fwrite(contents, 1U, length, file) == length;
  return (std::fclose(file) == 0) && ok;
}

/// Writes `code` to `path` and loads it as a host script; false when the
/// chunk raises, which is how each Lua-side check reports a failure.
bool run_at(const char *path, const char *code) noexcept {
  return write_file_at(path, code) && sc::load_script(path);
}

/// EXPECTATION: a global one script assigns, through a bare name, `_G` or
/// load(), stays in that script; the next script does not see it.
void test_globals_stay_in_their_script(engine::tests::TestContext &ctx) {
  ctx.check(run_at(kFirstPath, "counter = 1\n"
                               "_G.via_g = 2\n"
                               "load('via_load = 3')()\n"
                               "assert(via_g == 2 and via_load == 3)\n"
                               "assert(_G == _ENV)\n"),
            "the first script's globals are visible to itself");
  ctx.check(run_at(kSecondPath, "assert(counter == nil)\n"
                                "assert(via_g == nil)\n"
                                "assert(via_load == nil)\n"
                                "assert(_G == _ENV)\n"),
            "the second script sees none of the first script's globals");
  ctx.check(run_at(kFirstPath, "assert(counter == 1 and via_g == 2)\n"),
            "reloading a host script keeps its own namespace");
}

/// EXPECTATION: every route that writes a table refuses the engine
/// table, a service namespace, a standard library, Components, a value
/// type's metatable and the string metatable, with the read-only error.
void test_engine_api_is_read_only(engine::tests::TestContext &ctx) {
  ctx.check(
      run_at(kFirstPath,
             "local function refused(f)\n"
             "  local ok, err = pcall(f)\n"
             "  return not ok and tostring(err):find('read%-only') ~= nil\n"
             "end\n"
             "assert(refused(function() engine.log = nil end))\n"
             "assert(refused(function() engine.new_name = 1 end))\n"
             "assert(refused(function() rawset(engine, 'log', 1) end))\n"
             "assert(refused(function() table.insert(engine, 1) end))\n"
             "assert(refused(function() setmetatable(engine, {}) end))\n"
             "assert(refused(function() Physics.raycast = nil end))\n"
             "assert(refused(function() math.pi = 3 end))\n"
             "assert(refused(function() string.format = nil end))\n"
             "assert(refused(function() Components.Transform = 1 end))\n"
             "assert(refused(function()\n"
             "  getmetatable(vec3(0, 0, 0)).__add = nil end))\n"
             "assert(refused(function()\n"
             "  getmetatable('').__index = nil end))\n"
             "assert(type(engine.log) == 'function')\n"),
      "every write to the engine's API is refused");
}

/// EXPECTATION: rebinding an API name or `shared` rebinds it only in the
/// script that did it; the next script still sees the engine's tables.
void test_rebinding_is_local(engine::tests::TestContext &ctx) {
  ctx.check(run_at(kRebindPath, "engine = nil\n"
                               "Physics = 'mine'\n"
                               "shared = nil\n"
                               "assert(engine == nil)\n"),
            "a script may rebind an API name for itself");
  ctx.check(run_at(kSecondPath, "assert(type(engine) == 'table')\n"
                                "assert(type(Physics) == 'table')\n"
                                "assert(type(shared) == 'table')\n"),
            "another script still sees the engine's tables");
}

/// EXPECTATION: `shared` is the one table every script sees and may
/// write, so data crosses scripts only through it.
void test_shared_carries_data(engine::tests::TestContext &ctx) {
  ctx.check(run_at(kFirstPath, "shared.score = 42\n"),
            "a script writes shared");
  ctx.check(run_at(kSecondPath, "assert(shared.score == 42)\n"),
            "another script reads what it wrote");
}

/// EXPECTATION: a global function a host script defines is what the
/// engine calls by name, so namespaces keep C-side callbacks working.
void test_engine_calls_host_functions(engine::tests::TestContext &ctx) {
  ctx.check(run_at(kFirstPath, "function on_ns_probe()\n"
                               "  shared.probed = (shared.probed or 0) + 1\n"
                               "end\n"),
            "a host script defines a global function");
  ctx.check(sc::call_script_function("on_ns_probe"),
            "the engine finds it by name");
  ctx.check(run_at(kSecondPath, "assert(shared.probed == 1)\n"
                                "assert(on_ns_probe == nil)\n"),
            "the call ran once, and the function stays in its script");
}

/// EXPECTATION: collectgarbage answers the options that only observe or
/// run the collector, and refuses those that retune or stop it, so one
/// script cannot change the VM every script shares.
void test_collector_cannot_be_retuned(engine::tests::TestContext &ctx) {
  ctx.check(run_at(kFirstPath,
                   "assert(type(collectgarbage('count')) == 'number')\n"
                   "collectgarbage('step')\n"
                   "assert(not pcall(collectgarbage, 'stop'))\n"
                   "assert(not pcall(collectgarbage, 'generational'))\n"
                   "assert(not pcall(collectgarbage, 'setpause', 1))\n"
                   "assert(collectgarbage('isrunning'))\n"),
            "collectgarbage refuses every option that retunes the VM");
}

/// EXPECTATION: a namespace holds the API's names itself and has no
/// metatable, so a global read is one table lookup however many scripts
/// run -- the property that keeps isolation free at run time.
void test_namespace_reads_are_direct(engine::tests::TestContext &ctx) {
  ctx.check(run_at(kFirstPath,
                   "assert(getmetatable(_ENV) == nil)\n"
                   "assert(rawget(_ENV, 'engine') == engine)\n"
                   "assert(rawget(_ENV, 'shared') == shared)\n"
                   "setmetatable(_ENV, nil)\n"),
            "a namespace is a plain table holding the API's names");
}

constexpr const char *kModuleA =
    "owner = 'a'\n"
    "local M = {}\n"
    "function M.on_update(self, dt) shared.a_owner = owner end\n"
    "return M\n";
constexpr const char *kModuleB =
    "owner = 'b'\n"
    "local M = {}\n"
    "function M.on_update(self, dt) shared.b_owner = owner end\n"
    "return M\n";

/// Gives a new entity in `world` the script at `path`.
bool add_scripted(rt::World &world, const char *path) noexcept {
  const rt::Entity entity = world.create_scene_object(rt::Transform{});
  rt::ScriptComponent script{};
  std::snprintf(script.behaviours[0].scriptPath,
                sizeof(script.behaviours[0].scriptPath), "%s", path);
  return (entity != rt::kInvalidEntity) &&
         world.add_script_component(entity, script);
}

/// EXPECTATION: two entity script modules that assign the same global
/// each keep their own value, read after both modules have loaded.
void test_entity_modules_are_isolated(engine::tests::TestContext &ctx,
                                      rt::World &world) {
  ctx.check(write_file_at(kModuleAPath, kModuleA) &&
                write_file_at(kModuleBPath, kModuleB),
            "write two entity modules");
  ctx.check(add_scripted(world, kModuleAPath) &&
                add_scripted(world, kModuleBPath),
            "give two entities one module each");
  sc::dispatch_entity_scripts_begin_play(&world);
  sc::dispatch_entity_scripts_update(1.0F / 60.0F);
  ctx.check(run_at(kSecondPath, "assert(shared.a_owner == 'a')\n"
                                "assert(shared.b_owner == 'b')\n"
                                "assert(owner == nil)\n"),
            "each entity module reads its own global");
}

} // namespace

/// Runs the namespace contract against one scripting VM.
int main() {
  if (!sc::initialize_scripting()) {
    std::fprintf(stderr, "FAIL: initialize_scripting\n");
    return 1;
  }
  engine::tests::TestContext ctx;
  engine::core::ServiceLocator locator{};
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  ctx.check(world != nullptr, "allocate a world");

  test_globals_stay_in_their_script(ctx);
  test_engine_api_is_read_only(ctx);
  test_rebinding_is_local(ctx);
  test_shared_carries_data(ctx);
  test_engine_calls_host_functions(ctx);
  test_collector_cannot_be_retuned(ctx);
  test_namespace_reads_are_direct(ctx);
  if (world != nullptr) {
    rt::bind_scripting_runtime(world.get(), locator);
    test_entity_modules_are_isolated(ctx, *world);
  }

  sc::clear_entity_script_modules();
  sc::shutdown_scripting();
  world.reset();
  for (const char *path : {kFirstPath, kSecondPath, kRebindPath, kModuleAPath,
                           kModuleBPath}) {
    static_cast<void>(std::remove(path));
  }
  return ctx.finish("lua_script_namespaces");
}

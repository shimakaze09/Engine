// Regression tests for Lua dispatch hardening: the latched CPU instruction
// budget (a wedge script cannot refill its budget through pcall recovery or
// fresh coroutines, and the latch clears at the next dispatch boundary),
// panic-safe engine-to-Lua dispatch under hostile metatables, and script
// dispatch surviving synchronous entity destruction from callbacks.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <thread>

#include "../scripting_clock.h"
#include "engine/core/logging.h"
#include "engine/core/service_locator.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"

namespace {

constexpr const char *kTempScript = "lua_hardening_test.lua";

/// Writes the test script file.
bool write_script(const char *code) noexcept {
  FILE *f = nullptr;
#ifdef _WIN32
  if (fopen_s(&f, kTempScript, "w") != 0 || f == nullptr) {
    return false;
  }
#else
  f = std::fopen(kTempScript, "w");
  if (f == nullptr) {
    return false;
  }
#endif
  std::fputs(code, f);
  std::fclose(f);
  return true;
}

void remove_script() noexcept { std::remove(kTempScript); }

/// Writes contents to an arbitrary relative path.
bool write_file_at(const char *path, const char *contents) noexcept {
  FILE *f = nullptr;
#ifdef _WIN32
  if (fopen_s(&f, path, "w") != 0 || f == nullptr) {
    return false;
  }
#else
  f = std::fopen(path, "w");
  if (f == nullptr) {
    return false;
  }
#endif
  std::fputs(contents, f);
  std::fclose(f);
  return true;
}

/// Owns one scripting session bound to a fresh world for a test case.
struct ScriptingSession final {
  std::unique_ptr<engine::runtime::World> world;
  engine::core::ServiceLocator serviceLocator{};
  bool ok = false;

  ScriptingSession() noexcept {
    if (!engine::scripting::initialize_scripting()) {
      return;
    }
    world = std::unique_ptr<engine::runtime::World>(
        new (std::nothrow) engine::runtime::World());
    if (world == nullptr) {
      return;
    }
    engine::runtime::bind_scripting_runtime(world.get(), serviceLocator);
    engine::scripting::set_sandbox_enabled(true);
    ok = true;
  }

  ~ScriptingSession() noexcept {
    engine::scripting::set_instruction_limit(1000000);
    engine::scripting::clear_entity_script_modules();
    engine::scripting::shutdown_scripting();
  }
};

// -----------------------------------------------------------------------
// N-13: a pcall-wrapped busy loop must not wedge the dispatch — once the
// instruction budget is exhausted the whole load_script call fails.
// -----------------------------------------------------------------------
bool test_pcall_wedge_terminates() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }
  engine::scripting::set_instruction_limit(10000);

  const char *code = "while true do\n"
                     "  pcall(function() while true do end end)\n"
                     "end\n";
  if (!write_script(code)) {
    return false;
  }
  const bool loadOk = engine::scripting::load_script(kTempScript);
  remove_script();
  return !loadOk;
}

// -----------------------------------------------------------------------
// N-13: spawning fresh coroutines must not refill the budget — the latch
// is shared across threads, so the resume loop terminates promptly.
// -----------------------------------------------------------------------
bool test_coroutine_wedge_terminates() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }
  engine::scripting::set_instruction_limit(10000);

  const char *code =
      "while true do\n"
      "  local co = coroutine.create(function() while true do end end)\n"
      "  coroutine.resume(co)\n"
      "end\n";
  if (!write_script(code)) {
    return false;
  }
  const bool loadOk = engine::scripting::load_script(kTempScript);
  remove_script();
  return !loadOk;
}

// -----------------------------------------------------------------------
// N-13 boundary (migrated by issue #84): the exhaustion latch clears at the
// next FRAME boundary — not the next dispatch — so a wedged script cannot
// starve later frames while a well-behaved script still runs after it.
// -----------------------------------------------------------------------
bool test_budget_resets_at_next_dispatch() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }
  engine::scripting::set_instruction_limit(10000);

  const char *wedge = "while true do\n"
                      "  pcall(function() while true do end end)\n"
                      "end\n";
  if (!write_script(wedge) || engine::scripting::load_script(kTempScript)) {
    remove_script();
    return false;
  }

  const char *stillWedged = "shared.hardening_marker = 1\n";
  if (!write_script(stillWedged) ||
      engine::scripting::load_script(kTempScript)) {
    remove_script();
    return false;
  }

  engine::tests::publish_frame_index(1U);

  const char *sane = "shared.hardening_marker = 41\n"
                     "shared.hardening_marker = shared.hardening_marker + 1\n"
                     "function shared.verify_marker()\n"
                     "  if shared.hardening_marker ~= 42 then error('marker') end\n"
                     "end\n";
  if (!write_script(sane)) {
    return false;
  }
  const bool loadOk = engine::scripting::load_script(kTempScript) &&
                      engine::scripting::call_script_function("verify_marker");
  remove_script();
  return loadOk;
}

/// Installs a hostile _G metatable whose __index raises from any lookup of
/// an undefined global, then defines a sanity probe for later dispatches.
bool install_hostile_global_metatable() noexcept {
  const char *code =
      "shared.boom_count = 0\n"
      "setmetatable(_G, { __index = function() error('boom') end })\n"
      "function shared.probe_after_boom()\n"
      "  shared.boom_count = shared.boom_count + 1\n"
      "end\n";
  return write_script(code) && engine::scripting::load_script(kTempScript) &&
         engine::scripting::call_script_function("probe_after_boom");
}

// -----------------------------------------------------------------------
// N-04: a hostile _G metatable must not reach lua_atpanic — the collision
// dispatch looks up the global on_collision fallback under protection.
// -----------------------------------------------------------------------
bool test_collision_dispatch_survives_hostile_metatable() noexcept {
  ScriptingSession session{};
  if (!session.ok || !install_hostile_global_metatable()) {
    return false;
  }

  const engine::core::Entity pairData[2] = {{1U, 1U}, {2U, 1U}};
  engine::scripting::dispatch_physics_callbacks(pairData, 1U);
  remove_script();
  return engine::scripting::call_script_function("probe_after_boom");
}

std::size_t hostile_fired_event_count() noexcept { return 1U; }

bool hostile_fired_event_at(std::size_t index, engine::core::Entity *outEntity,
                            const char **outName) noexcept {
  if ((index != 0U) || (outEntity == nullptr) || (outName == nullptr)) {
    return false;
  }
  *outEntity = engine::core::Entity{};
  *outName = "footstep";
  return true;
}

// -----------------------------------------------------------------------
// N-04: the animation-event dispatch looks up the global on_anim_event
// fallback under protection, so the hostile metatable cannot abort.
// -----------------------------------------------------------------------
bool test_anim_event_dispatch_survives_hostile_metatable() noexcept {
  ScriptingSession session{};
  if (!session.ok || !install_hostile_global_metatable()) {
    return false;
  }

  engine::scripting::AnimationScriptBridge bridge{};
  bridge.firedEventCount = &hostile_fired_event_count;
  bridge.firedEventAt = &hostile_fired_event_at;
  engine::scripting::set_animation_script_bridge(bridge);
  engine::scripting::dispatch_animation_event_callbacks();
  engine::scripting::set_animation_script_bridge(
      engine::scripting::AnimationScriptBridge{});

  remove_script();
  return engine::scripting::call_script_function("probe_after_boom");
}

// -----------------------------------------------------------------------
// N-04: a script module with a hostile metatable on its returned table
// raises from the on_tick field lookup — the tick dispatch must log and
// survive instead of aborting, and the entity is marked faulted.
// -----------------------------------------------------------------------
bool test_tick_dispatch_survives_hostile_module_metatable() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }

  const char *code =
      "return setmetatable({}, { __index = function() error('boom') end })\n";
  if (!write_script(code)) {
    return false;
  }

  const engine::runtime::Entity entity = session.world->create_entity();
  engine::runtime::ScriptComponent sc{};
  std::snprintf(sc.behaviours[0].scriptPath, sizeof(sc.behaviours[0].scriptPath), "%s", kTempScript);
  if ((entity == engine::runtime::kInvalidEntity) ||
      !session.world->add_script_component(entity, sc)) {
    remove_script();
    return false;
  }

  engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
  remove_script();

  const char *sane = "function shared.verify_alive_after_module_boom()\n"
                     "end\n";
  return write_script(sane) && engine::scripting::load_script(kTempScript) &&
         engine::scripting::call_script_function(
             "verify_alive_after_module_boom");
}

/// Adds a script component pointing at path to a fresh scene entity.
engine::runtime::Entity add_scripted_entity(engine::runtime::World *world,
                                            const char *path) noexcept {
  const engine::runtime::Entity entity = world->create_entity();
  if (entity == engine::runtime::kInvalidEntity) {
    return engine::runtime::kInvalidEntity;
  }
  engine::runtime::ScriptComponent sc{};
  std::snprintf(sc.behaviours[0].scriptPath, sizeof(sc.behaviours[0].scriptPath), "%s", path);
  if (!world->add_script_component(entity, sc)) {
    return engine::runtime::kInvalidEntity;
  }
  return entity;
}

// -----------------------------------------------------------------------
// N-14: a script's on_tick synchronously destroying another scripted
// entity must not skip surviving entities' ticks that frame (dense-array
// swap-and-pop moved the last component into the destroyed slot), and
// each surviving script must keep running its own module (distinct
// per-module counters would cross on cache pollution). Both orderings:
// victim before killer, and killer before victim.
// -----------------------------------------------------------------------
bool test_tick_destroy_no_skipped_ticks() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }

  const char *victim = "local M = {}\n"
                       "function M.on_begin_play(self)\n"
                       "  shared.victim_handle = self\n"
                       "end\n"
                       "function M.on_tick(self, dt)\n"
                       "  shared.victim_ticks = shared.victim_ticks + 1\n"
                       "end\n"
                       "return M\n";
  const char *killer = "local M = {}\n"
                       "function M.on_tick(self, dt)\n"
                       "  shared.killer_ticks = shared.killer_ticks + 1\n"
                       "  if shared.victim_handle ~= nil then\n"
                       "    engine.destroy_entity(shared.victim_handle)\n"
                       "    shared.victim_handle = nil\n"
                       "  end\n"
                       "end\n"
                       "return M\n";
  const char *counterA = "local M = {}\n"
                         "function M.on_tick(self, dt)\n"
                         "  shared.a_ticks = shared.a_ticks + 1\n"
                         "end\n"
                         "return M\n";
  const char *counterB = "local M = {}\n"
                         "function M.on_tick(self, dt)\n"
                         "  shared.b_ticks = shared.b_ticks + 1\n"
                         "end\n"
                         "return M\n";
  const char *prelude =
      "shared.victim_ticks = 0\n"
      "shared.killer_ticks = 0\n"
      "shared.a_ticks = 0\n"
      "shared.b_ticks = 0\n"
      "function shared.verify_first_frame()\n"
      "  if shared.victim_ticks ~= 1 then error('victim ' .. shared.victim_ticks) end\n"
      "  if shared.killer_ticks ~= 1 then error('killer ' .. shared.killer_ticks) end\n"
      "  if shared.a_ticks ~= 1 then error('a ' .. shared.a_ticks) end\n"
      "  if shared.b_ticks ~= 1 then error('b ' .. shared.b_ticks) end\n"
      "end\n"
      "function shared.verify_second_frame()\n"
      "  if shared.victim_ticks ~= 1 then error('victim2 ' .. shared.victim_ticks) end\n"
      "  if shared.killer_ticks ~= 2 then error('killer2 ' .. shared.killer_ticks) end\n"
      "  if shared.a_ticks ~= 2 then error('a2 ' .. shared.a_ticks) end\n"
      "  if shared.b_ticks ~= 2 then error('b2 ' .. shared.b_ticks) end\n"
      "end\n"
      "function shared.verify_reversed_frame()\n"
      "  if shared.victim_ticks ~= 0 then error('victimR ' .. shared.victim_ticks) end\n"
      "  if shared.killer_ticks ~= 1 then error('killerR ' .. shared.killer_ticks) end\n"
      "  if shared.a_ticks ~= 1 then error('aR ' .. shared.a_ticks) end\n"
      "  if shared.b_ticks ~= 1 then error('bR ' .. shared.b_ticks) end\n"
      "end\n";

  if (!write_file_at("hardening_victim.lua", victim) ||
      !write_file_at("hardening_killer.lua", killer) ||
      !write_file_at("hardening_counter_a.lua", counterA) ||
      !write_file_at("hardening_counter_b.lua", counterB) ||
      !write_script(prelude) || !engine::scripting::load_script(kTempScript)) {
    return false;
  }

  engine::runtime::World *world = session.world.get();
  engine::runtime::Entity firstWave[4] = {
      add_scripted_entity(world, "hardening_victim.lua"),
      add_scripted_entity(world, "hardening_killer.lua"),
      add_scripted_entity(world, "hardening_counter_a.lua"),
      add_scripted_entity(world, "hardening_counter_b.lua")};
  bool ok = (firstWave[0] != engine::runtime::kInvalidEntity) &&
            (firstWave[1] != engine::runtime::kInvalidEntity) &&
            (firstWave[2] != engine::runtime::kInvalidEntity) &&
            (firstWave[3] != engine::runtime::kInvalidEntity);

  if (ok) {
    engine::scripting::dispatch_entity_scripts_begin_play(world);

    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    ok = engine::scripting::call_script_function("verify_first_frame");
  }

  if (ok) {
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    ok = engine::scripting::call_script_function("verify_second_frame");
  }

  if (ok) {
    // Hooks run in ascending entity index, so the killer must take a lower
    // index than its victim. The second wave is created before the first
    // is destroyed, on fresh indices in creation order, so the order does
    // not hang on which freed slot the World hands back first.
    engine::scripting::clear_entity_script_modules();
    ok = engine::scripting::load_script(kTempScript) &&
         (add_scripted_entity(world, "hardening_killer.lua") !=
          engine::runtime::kInvalidEntity) &&
         (add_scripted_entity(world, "hardening_victim.lua") !=
          engine::runtime::kInvalidEntity) &&
         (add_scripted_entity(world, "hardening_counter_a.lua") !=
          engine::runtime::kInvalidEntity) &&
         (add_scripted_entity(world, "hardening_counter_b.lua") !=
          engine::runtime::kInvalidEntity);
    for (const engine::runtime::Entity entity : firstWave) {
      static_cast<void>(world->destroy_entity(entity));
    }
  }

  if (ok) {
    engine::scripting::dispatch_entity_scripts_begin_play(world);

    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    ok = engine::scripting::call_script_function("verify_reversed_frame");
  }

  std::remove("hardening_victim.lua");
  std::remove("hardening_killer.lua");
  std::remove("hardening_counter_a.lua");
  std::remove("hardening_counter_b.lua");
  remove_script();
  return ok;
}

// -----------------------------------------------------------------------
// One script spending the frame's shared instruction budget faults that
// script alone. Every hook dispatched after it that frame used to fail at
// its first instruction and fault its own entity, so a single runaway loop
// disabled the player, camera and UI scripts for the rest of the session.
// They are skipped for the frame instead, and tick again the next.
// -----------------------------------------------------------------------
bool test_budget_overrun_faults_only_the_spender() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }
  engine::scripting::set_instruction_limit(10000);

  const char *runaway = "local M = {}\n"
                        "function M.on_tick(self, dt)\n"
                        "  shared.runaway_ticks = shared.runaway_ticks + 1\n"
                        "  while true do end\n"
                        "end\n"
                        "return M\n";
  const char *innocent = "local M = {}\n"
                         "function M.on_tick(self, dt)\n"
                         "  shared.innocent_ticks = shared.innocent_ticks + 1\n"
                         "end\n"
                         "return M\n";
  const char *prelude =
      "shared.runaway_ticks = 0\n"
      "shared.innocent_ticks = 0\n"
      "function shared.verify_overrun_frame()\n"
      "  if shared.runaway_ticks ~= 1 then error('runaway ' .. shared.runaway_ticks) end\n"
      "  if shared.innocent_ticks ~= 0 then error('innocent ' .. shared.innocent_ticks) end\n"
      "end\n"
      "function shared.verify_later_frames()\n"
      "  if shared.runaway_ticks ~= 1 then error('runaway2 ' .. shared.runaway_ticks) end\n"
      "  if shared.innocent_ticks ~= 2 then error('innocent2 ' .. shared.innocent_ticks) "
      "end\n"
      "end\n";
  bool ok = write_file_at("hardening_runaway.lua", runaway) &&
            write_file_at("hardening_innocent.lua", innocent) &&
            write_script(prelude) &&
            engine::scripting::load_script(kTempScript);

  engine::runtime::World *world = session.world.get();
  // The runaway takes the lower index, so it is dispatched first.
  ok = ok &&
       (add_scripted_entity(world, "hardening_runaway.lua") !=
        engine::runtime::kInvalidEntity) &&
       (add_scripted_entity(world, "hardening_innocent.lua") !=
        engine::runtime::kInvalidEntity);
  if (ok) {
    engine::scripting::dispatch_entity_scripts_begin_play(world);
    engine::tests::publish_frame_index(1U);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    engine::tests::publish_frame_index(2U);
    ok = engine::scripting::call_script_function("verify_overrun_frame");
  }
  if (ok) {
    engine::tests::publish_frame_index(3U);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    engine::tests::publish_frame_index(4U);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    engine::tests::publish_frame_index(5U);
    ok = engine::scripting::call_script_function("verify_later_frames");
  }

  std::remove("hardening_runaway.lua");
  std::remove("hardening_innocent.lua");
  remove_script();
  return ok;
}

// -----------------------------------------------------------------------
// #65 item 1: a first-time module load under an exhausted sandbox memory
// cap raises LUA_ERRMEM from C context (luaL_loadfile's chunk-name push,
// the module-table luaL_ref) — it must fail cleanly and the engine must
// keep running instead of hitting lua_atpanic/abort. Once memory is
// available again the module loads and ticks normally.
// -----------------------------------------------------------------------
bool test_module_load_survives_memory_exhaustion() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }

  const char *prelude = "shared.memcap_ticks = 0\n"
                        "function shared.verify_alive_after_memcap() end\n";
  const char *mod = "local M = {}\n"
                    "function M.on_tick(self, dt)\n"
                    "  shared.memcap_ticks = shared.memcap_ticks + 1\n"
                    "end\n"
                    "return M\n";
  if (!write_script(prelude) || !engine::scripting::load_script(kTempScript) ||
      !write_file_at("hardening_memcap.lua", mod)) {
    remove_script();
    return false;
  }

  const engine::runtime::Entity entity =
      add_scripted_entity(session.world.get(), "hardening_memcap.lua");
  bool ok = entity != engine::runtime::kInvalidEntity;

  if (ok) {
    engine::scripting::set_memory_limit(1024U);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    engine::scripting::set_memory_limit(64U * 1024U * 1024U);
    ok = engine::scripting::call_script_function("verify_alive_after_memcap");
  }

  if (ok) {
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    const char *verify = "function shared.verify_memcap_recovered()\n"
                         "  if shared.memcap_ticks ~= 1 then\n"
                         "    error('ticks ' .. shared.memcap_ticks)\n"
                         "  end\n"
                         "end\n";
    ok = write_script(verify) && engine::scripting::load_script(kTempScript) &&
         engine::scripting::call_script_function("verify_memcap_recovered");
  }

  std::remove("hardening_memcap.lua");
  remove_script();
  return ok;
}

// -----------------------------------------------------------------------
// #65 item 1: a hot-reload attempt (mtime changed) under an exhausted
// memory cap fails cleanly — the old module stays installed, the engine
// keeps running — and a later good save under normal memory reloads.
// -----------------------------------------------------------------------
bool test_module_reload_survives_memory_exhaustion() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }

  const char *prelude = "shared.reload_memcap_marker = 0\n"
                        "function shared.verify_alive_after_reload_memcap() end\n";
  const char *v1 = "local M = {}\n"
                   "function M.on_tick(self, dt)\n"
                   "  shared.reload_memcap_marker = 1\n"
                   "end\n"
                   "return M\n";
  if (!write_script(prelude) || !engine::scripting::load_script(kTempScript) ||
      !write_file_at("hardening_reload_memcap.lua", v1)) {
    remove_script();
    return false;
  }

  const engine::runtime::Entity entity =
      add_scripted_entity(session.world.get(), "hardening_reload_memcap.lua");
  bool ok = entity != engine::runtime::kInvalidEntity;
  if (ok) {
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
  }

  if (ok) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const char *v2 = "local M = {}\n"
                     "function M.on_tick(self, dt)\n"
                     "  shared.reload_memcap_marker = 2\n"
                     "end\n"
                     "return M\n";
    ok = write_file_at("hardening_reload_memcap.lua", v2);
  }

  if (ok) {
    engine::scripting::set_memory_limit(1024U);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    engine::scripting::set_memory_limit(64U * 1024U * 1024U);
    ok = engine::scripting::call_script_function(
        "verify_alive_after_reload_memcap");
  }

  if (ok) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const char *v3 = "local M = {}\n"
                     "function M.on_tick(self, dt)\n"
                     "  shared.reload_memcap_marker = 3\n"
                     "end\n"
                     "return M\n";
    ok = write_file_at("hardening_reload_memcap.lua", v3);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    const char *verify = "function shared.verify_reload_recovered()\n"
                         "  if shared.reload_memcap_marker ~= 3 then\n"
                         "    error('marker ' .. shared.reload_memcap_marker)\n"
                         "  end\n"
                         "end\n";
    ok = ok && write_script(verify) &&
         engine::scripting::load_script(kTempScript) &&
         engine::scripting::call_script_function("verify_reload_recovered");
  }

  std::remove("hardening_reload_memcap.lua");
  remove_script();
  return ok;
}

// -----------------------------------------------------------------------
// #65 item 3: an on_reload hook that destroys a scripted entity mid-walk
// must not skip any surviving pre-walk entity (dense-array swap-and-pop
// moved the last component into the destroyed slot, so the direct
// for_each walk skipped it). Every surviving pre-walk entity gets its
// reload delivered exactly once; the destroyed entity gets none after
// destruction. The killer destroys the FIRST entity (already delivered),
// which on the base walk relocates the last, not-yet-visited entity into
// a visited slot.
// -----------------------------------------------------------------------
bool test_reload_hook_destroy_delivers_exactly_once() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }

  const char *prelude = "shared.reload_counts = {}\n"
                        "shared.spawn_order = {}\n"
                        "shared.reload_total = 0\n"
                        "shared.reload_killed = false\n";
  const char *v1 = "local M = {}\n"
                   "function M.on_begin_play(self)\n"
                   "  shared.spawn_order[#shared.spawn_order + 1] = self\n"
                   "end\n"
                   "function M.on_tick(self, dt) end\n"
                   "return M\n";
  if (!write_script(prelude) || !engine::scripting::load_script(kTempScript) ||
      !write_file_at("hardening_reload_walk.lua", v1)) {
    remove_script();
    return false;
  }

  engine::runtime::World *world = session.world.get();
  bool ok = true;
  for (int i = 0; i < 4 && ok; ++i) {
    ok = add_scripted_entity(world, "hardening_reload_walk.lua") !=
         engine::runtime::kInvalidEntity;
  }

  if (ok) {
    engine::scripting::dispatch_entity_scripts_begin_play(world);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
  }

  if (ok) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const char *v2 = "local M = {}\n"
                     "function M.on_reload(self, state)\n"
                     "  shared.reload_total = shared.reload_total + 1\n"
                     "  shared.reload_counts[self] = (shared.reload_counts[self] or 0) + 1\n"
                     "  if self == shared.spawn_order[2] and not shared.reload_killed then\n"
                     "    shared.reload_killed = true\n"
                     "    engine.destroy_entity(shared.spawn_order[1])\n"
                     "  end\n"
                     "end\n"
                     "function M.on_tick(self, dt) end\n"
                     "return M\n";
    ok = write_file_at("hardening_reload_walk.lua", v2);
  }

  if (ok) {
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    const char *verify =
        "function shared.verify_reload_walk()\n"
        "  if shared.reload_total ~= 4 then error('total ' .. shared.reload_total) end\n"
        "  for i = 1, 4 do\n"
        "    local expected = 1\n"
        "    local got = shared.reload_counts[shared.spawn_order[i]] or 0\n"
        "    if got ~= expected then\n"
        "      error('entity ' .. i .. ' delivered ' .. got)\n"
        "    end\n"
        "  end\n"
        "end\n";
    ok = write_script(verify) && engine::scripting::load_script(kTempScript) &&
         engine::scripting::call_script_function("verify_reload_walk");
  }

  std::remove("hardening_reload_walk.lua");
  remove_script();
  return ok;
}

// -----------------------------------------------------------------------
// #65 item 3: an on_save_state hook that destroys a scripted entity
// mid-capture-walk must not skip any surviving pre-walk entity's state
// capture — every surviving entity's on_reload then receives its own
// captured state table.
// -----------------------------------------------------------------------
bool test_save_state_capture_survives_destroy() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }

  const char *prelude = "shared.cap_order = {}\n"
                        "shared.saves_total = 0\n"
                        "shared.save_killed = false\n"
                        "shared.states_received = 0\n";
  const char *v1 = "local M = {}\n"
                   "function M.on_begin_play(self)\n"
                   "  shared.cap_order[#shared.cap_order + 1] = self\n"
                   "end\n"
                   "function M.on_save_state(self)\n"
                   "  shared.saves_total = shared.saves_total + 1\n"
                   "  if self == shared.cap_order[2] and not shared.save_killed then\n"
                   "    shared.save_killed = true\n"
                   "    engine.destroy_entity(shared.cap_order[1])\n"
                   "  end\n"
                   "  return { marker = true }\n"
                   "end\n"
                   "function M.on_tick(self, dt) end\n"
                   "return M\n";
  if (!write_script(prelude) || !engine::scripting::load_script(kTempScript) ||
      !write_file_at("hardening_capture_walk.lua", v1)) {
    remove_script();
    return false;
  }

  engine::runtime::World *world = session.world.get();
  bool ok = true;
  for (int i = 0; i < 4 && ok; ++i) {
    ok = add_scripted_entity(world, "hardening_capture_walk.lua") !=
         engine::runtime::kInvalidEntity;
  }

  if (ok) {
    engine::scripting::dispatch_entity_scripts_begin_play(world);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
  }

  if (ok) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const char *v2 = "local M = {}\n"
                     "function M.on_reload(self, state)\n"
                     "  if state ~= nil and state.marker == true then\n"
                     "    shared.states_received = shared.states_received + 1\n"
                     "  end\n"
                     "end\n"
                     "function M.on_tick(self, dt) end\n"
                     "return M\n";
    ok = write_file_at("hardening_capture_walk.lua", v2);
  }

  if (ok) {
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    const char *verify =
        "function shared.verify_capture_walk()\n"
        "  if shared.saves_total ~= 4 then error('saves ' .. shared.saves_total) end\n"
        "  if shared.states_received ~= 3 then\n"
        "    error('states ' .. shared.states_received)\n"
        "  end\n"
        "end\n";
    ok = write_script(verify) && engine::scripting::load_script(kTempScript) &&
         engine::scripting::call_script_function("verify_capture_walk");
  }

  std::remove("hardening_capture_walk.lua");
  remove_script();
  return ok;
}

// -----------------------------------------------------------------------
// S-8: a broken save must not retry the reload every frame — the failed
// attempt (which re-runs every entity's on_save_state capture and logs a
// traceback) latches the broken file's mtime and retries only when the
// file changes again. A subsequent good save reloads successfully.
// -----------------------------------------------------------------------
/// Counts the log lines naming the storm test's deliberate reload failure.
int g_stormFailureLogs = 0;
void count_storm_failures(engine::core::LogLevel, const char *,
                          const char *message, void *) noexcept {
  if ((message != nullptr) &&
      (std::strstr(message, "intentional reload failure") != nullptr)) {
    ++g_stormFailureLogs;
  }
}

/// A save that does not load is tried once, not every frame, and a
/// reload that fails runs none of the live instances' on_save_state hooks
/// (#682): they are user code with effects of their own, so they run only
/// once the new module has loaded and the swap is certain.
bool test_failed_reload_does_not_retry_every_frame() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }

  const char *prelude = "shared.storm_saves = 0\n"
                        "shared.storm_marker = 0\n";
  const char *v1 = "local M = {}\n"
                   "function M.on_save_state(self)\n"
                   "  shared.storm_saves = shared.storm_saves + 1\n"
                   "  return { ok = true }\n"
                   "end\n"
                   "function M.on_tick(self, dt)\n"
                   "  shared.storm_marker = 1\n"
                   "end\n"
                   "return M\n";
  if (!write_script(prelude) || !engine::scripting::load_script(kTempScript) ||
      !write_file_at("hardening_reload_storm.lua", v1)) {
    remove_script();
    return false;
  }

  bool ok =
      add_scripted_entity(session.world.get(), "hardening_reload_storm.lua") !=
      engine::runtime::kInvalidEntity;
  if (ok) {
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
  }

  if (ok) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const char *broken = "error('intentional reload failure')\n";
    ok = write_file_at("hardening_reload_storm.lua", broken);
  }

  if (ok) {
    // The failure's only outward sign is its log line, so this case
    // turns logging on for the three dispatches it counts.
    g_stormFailureLogs = 0;
    const bool logging = engine::core::initialize_logging();
    const bool sink = logging && engine::core::log_register_sink(
                                     &count_storm_failures, nullptr);
    for (int i = 0; i < 3; ++i) {
      engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    }
    if (sink) {
      engine::core::log_unregister_sink(&count_storm_failures, nullptr);
    }
    if (logging) {
      engine::core::shutdown_logging();
    }
    if (!sink || (g_stormFailureLogs != 1)) {
      std::printf("(the broken save was tried %d times) ", g_stormFailureLogs);
      ok = false;
    }
    const char *verifyNoSave =
        "function shared.verify_single_attempt()\n"
        "  if shared.storm_saves ~= 0 then error('saves ' .. shared.storm_saves) end\n"
        "end\n";
    ok = ok && write_script(verifyNoSave) &&
         engine::scripting::load_script(kTempScript) &&
         engine::scripting::call_script_function("verify_single_attempt");
  }

  if (ok) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const char *v2 = "local M = {}\n"
                     "function M.on_reload(self, state)\n"
                     "  if state ~= nil and state.ok == true then\n"
                     "    shared.storm_marker = 2\n"
                     "  end\n"
                     "end\n"
                     "function M.on_tick(self, dt) end\n"
                     "return M\n";
    ok = write_file_at("hardening_reload_storm.lua", v2);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    const char *verifyRecovered =
        "function shared.verify_storm_recovered()\n"
        "  if shared.storm_saves ~= 1 then error('saves2 ' .. shared.storm_saves) end\n"
        "  if shared.storm_marker ~= 2 then error('marker ' .. shared.storm_marker) end\n"
        "end\n";
    ok = ok && write_script(verifyRecovered) &&
         engine::scripting::load_script(kTempScript) &&
         engine::scripting::call_script_function("verify_storm_recovered");
  }

  std::remove("hardening_reload_storm.lua");
  remove_script();
  return ok;
}

/// A module save whose chunk fails part-way leaves nothing of what it
/// did (#682): the global it set and the entity it spawned are gone, and
/// the live module keeps serving. The same chunk ending cleanly lands
/// both, once.
bool test_failed_module_reload_leaves_no_trace() noexcept {
  ScriptingSession session{};
  if (!session.ok) {
    return false;
  }
  const char *v1 = "local M = {}\n"
                   "function M.on_tick(self, dt) shared.tick_version = 1 end\n"
                   "return M\n";
  if (!write_script("shared.tick_version = 0\n") ||
      !engine::scripting::load_script(kTempScript) ||
      !write_file_at("hardening_module_trace.lua", v1)) {
    remove_script();
    return false;
  }
  bool ok =
      add_scripted_entity(session.world.get(), "hardening_module_trace.lua") !=
      engine::runtime::kInvalidEntity;
  if (ok) {
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
  }
  const std::size_t aliveBefore = session.world->alive_entity_count();

  if (ok) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const char *broken = "shared.leaked_global = 42\n"
                         "engine.spawn_entity()\n"
                         "error('module reload failure')\n";
    ok = write_file_at("hardening_module_trace.lua", broken);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    engine::scripting::flush_deferred_mutations();
  }
  if (ok && (session.world->alive_entity_count() != aliveBefore)) {
    std::printf("(the failed reload left %zu entities) ",
                session.world->alive_entity_count() - aliveBefore);
    ok = false;
  }
  if (ok) {
    const char *verifyNoTrace =
        "function shared.verify_no_trace()\n"
        "  if shared.leaked_global ~= nil then error('global leaked') end\n"
        "  if shared.tick_version ~= 1 then error('old module lost') end\n"
        "end\n";
    ok = write_script(verifyNoTrace) &&
         engine::scripting::load_script(kTempScript) &&
         engine::scripting::call_script_function("verify_no_trace");
  }

  if (ok) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const char *v2 = "shared.landed_global = 7\n"
                     "engine.spawn_entity()\n"
                     "local M = {}\n"
                     "function M.on_tick(self, dt) shared.tick_version = 2 end\n"
                     "return M\n";
    ok = write_file_at("hardening_module_trace.lua", v2);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    engine::scripting::dispatch_entity_scripts_update(1.0F / 60.0F);
    engine::scripting::flush_deferred_mutations();
  }
  if (ok && (session.world->alive_entity_count() != aliveBefore + 1U)) {
    std::printf("(the committed reload left %zu entities, expected 1) ",
                session.world->alive_entity_count() - aliveBefore);
    ok = false;
  }
  if (ok) {
    const char *verifyLanded =
        "function shared.verify_landed()\n"
        "  if shared.landed_global ~= 7 then error('global missing') end\n"
        "  if shared.tick_version ~= 2 then error('new module not serving') end\n"
        "end\n";
    ok = write_script(verifyLanded) &&
         engine::scripting::load_script(kTempScript) &&
         engine::scripting::call_script_function("verify_landed");
  }

  std::remove("hardening_module_trace.lua");
  remove_script();
  return ok;
}

} // namespace

/// Runs this executable or test program.
int main() {
  int failures = 0;

  struct TestCase {
    const char *name;
    bool (*fn)();
  };

  const TestCase tests[] = {
      {"pcall_wedge_terminates", test_pcall_wedge_terminates},
      {"coroutine_wedge_terminates", test_coroutine_wedge_terminates},
      {"budget_resets_at_next_frame", test_budget_resets_at_next_dispatch},
      {"collision_dispatch_survives_hostile_metatable",
       test_collision_dispatch_survives_hostile_metatable},
      {"anim_event_dispatch_survives_hostile_metatable",
       test_anim_event_dispatch_survives_hostile_metatable},
      {"tick_dispatch_survives_hostile_module_metatable",
       test_tick_dispatch_survives_hostile_module_metatable},
      {"tick_destroy_no_skipped_ticks", test_tick_destroy_no_skipped_ticks},
      {"budget_overrun_faults_only_the_spender",
       test_budget_overrun_faults_only_the_spender},
      {"module_load_survives_memory_exhaustion",
       test_module_load_survives_memory_exhaustion},
      {"module_reload_survives_memory_exhaustion",
       test_module_reload_survives_memory_exhaustion},
      {"reload_hook_destroy_delivers_exactly_once",
       test_reload_hook_destroy_delivers_exactly_once},
      {"save_state_capture_survives_destroy",
       test_save_state_capture_survives_destroy},
      {"failed_module_reload_leaves_no_trace",
       test_failed_module_reload_leaves_no_trace},
      {"failed_reload_does_not_retry_every_frame",
       test_failed_reload_does_not_retry_every_frame},
  };

  for (const auto &tc : tests) {
    std::printf("  lua_hardening_test::%s ... ", tc.name);
    std::fflush(stdout);
    if (tc.fn()) {
      std::printf("PASS\n");
    } else {
      std::printf("FAIL\n");
      ++failures;
    }
  }

  return (failures == 0) ? 0 : 1;
}

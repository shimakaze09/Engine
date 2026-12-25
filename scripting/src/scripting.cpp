// Implements scripting behavior for the Engine Lua scripting system.

#include "engine/scripting/scripting.h"
#include "animation_bindings.h"
#include "asset_bindings.h"
#include "audio_bindings.h"
#include "binding_util.h"
#include "body_bindings.h"
#include "camera_bindings.h"
#include "collision_bindings.h"
#include "component_view_bindings.h"
#include "console_commands.h"
#include "coroutine_bindings.h"
#include "debug_bindings.h"
#include "deferred_mutations.h"
#include "deterministic_math_library.h"
#include "effects_bindings.h"
#include "engine/scripting/bindable_api.h"
#include "engine/scripting/dap_server.h"
#include "engine/scripting/script_limits.h"
#include "entity_handle.h"
#include "entity_lifecycle_bindings.h"
#include "entity_pool_bindings.h"
#include "entity_script_bindings.h"
#include "game_bindings.h"
#include "input_bindings.h"
#include "interpolation_math_library.h"
#include "light_bindings.h"
#include "lua_math_values.h"
#include "lua_state.h"
#include "mesh_material_bindings.h"
#include "navigation_bindings.h"
#include "persist_bindings.h"
#include "physics_bindings.h"
#include "random_bindings.h"
#include "reload_transaction.h"
#include "render_layer_bindings.h"
#include "runtime_binding.h"
#include "scene_bindings.h"
#include "script_chunk.h"
#include "script_function.h"
#include "script_namespaces.h"
#include "script_property_bindings.h"
#include "script_reload.h"
#include "service_namespaces.h"
#include "timer_bindings.h"
#include "touch_bindings.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "engine/core/input.h"
#include "engine/core/logging.h"
#include "engine/core/mem_tracker.h"
#include "engine/core/profiler.h"
#include "engine/core/string_util.h"
#include "engine/core/test_counter.h"
#include "engine/core/thread_affinity.h"
#include "engine/core/vfs.h"
#include "engine/math/quat.h"
#include "engine/scripting/services/audio_services.h"
#include "engine/scripting/services/world_services.h"

#if defined(ENGINE_TEST_HOOKS)
#include "scripting_test_hooks.h"
#endif

namespace engine::scripting {

void register_generated_bindings(lua_State *L) noexcept;
namespace {

core::SimulationClock g_clock{};

/// Publishes the zero clock. Run-scoped: a run's end must zero it so a
/// later run's begin-play/start callbacks — which fire before the
/// pipeline's first per-frame publication — cannot observe the previous
/// run's time. Ordinary scene transitions keep the VM and the run alive
/// and never come through here, so the clock stays continuous across
/// engine.load_scene.
void reset_clock_bindings() noexcept {
  g_clock = core::SimulationClock{};
  refill_debug_instruction_budget();
}

/// One hot-reload watch entry: a script path and its last known mtime.
struct WatchedScript final {
  char path[512] = {};
  std::int64_t mtime = 0;
};

constexpr std::size_t kMaxWatchedScripts = 16U;
WatchedScript g_watchedScripts[kMaxWatchedScripts] = {};
std::size_t g_watchedScriptCount = 0U;
core::TestCounter g_scriptMtimeReads{};

/// Returns the Lua state owned by the scripting context.
lua_State *lua_state() noexcept { return current_lua_state(); }

// Memory limit for the Lua allocator (bytes).
std::size_t g_memoryLimit = kDefaultMemoryLimit;
std::size_t g_memoryUsed = 0U;

void refresh_lua_hook() noexcept;

void refresh_lua_hook() noexcept { refresh_debug_lua_hook(); }

/// Last-resort panic logger: an unprotected Lua error is about to abort
/// the process, so record the error message before Lua calls abort().
int scripting_lua_panic(lua_State *state) noexcept {
  const char *message = lua_tostring(state, -1);
  char logBuffer[512] = {};
  std::snprintf(logBuffer, sizeof(logBuffer),
                "unprotected lua error, aborting: %s",
                (message != nullptr) ? message : "unknown lua error");
  core::log_message(core::LogLevel::Fatal, "scripting", logBuffer);
  return 0;
}

int lua_engine_start_coroutine(lua_State *state) noexcept {
  return start_lua_coroutine(
      state, static_cast<float>(g_clock.simulationSeconds), g_clock.frameIndex,
      log_lua_error, arm_debug_lua_hook);
}

// --- Entity lifecycle completeness ---

/// Registers the full Lua API on one global engine table: the manual
/// wrappers first, then the generated bindings last. Each generated
/// binding asserts that no manual wrapper already claimed its name, so a
/// name has one owner; registering them last is what lets that check see
/// every manual registration.
/// The functions `engine` exposes directly; the grouped bindings register
/// the rest. Names are unique across both, so the order sets nothing.
constexpr ScriptFunction kEngineFunctions[] = {
    {"on_touch", &lua_engine_on_touch, "fun(callback: function): boolean"},
    {"on_gesture", &lua_engine_on_gesture,
     "fun(type: string, callback: function): boolean"},
    {"set_touch_mouse_emulation", &lua_engine_set_touch_mouse_emulation,

     "fun(enabled: boolean)"},
    {"profiler_enable", &lua_engine_profiler_enable,
     "fun(enabled?: boolean): boolean"},
    {"profiler_reset", &lua_engine_profiler_reset, "fun()"},
    {"profiler_get_count", &lua_engine_profiler_get_count,
     "fun(name: string): integer"},
    {"debugger_enable", &lua_engine_debugger_enable,
     "fun(enabled?: boolean): boolean"},
    {"debugger_add_breakpoint", &lua_engine_debugger_add_breakpoint,
     "fun(file: string, line: integer): boolean"},
    {"debugger_clear_breakpoints", &lua_engine_debugger_clear_breakpoints,

     "fun(): boolean"},
    {"debugger_add_watch", &lua_engine_debugger_add_watch,
     "fun(expression: string): boolean"},
    {"debugger_clear_watches", &lua_engine_debugger_clear_watches, "fun()"},
    {"debugger_last_breakpoint", &lua_engine_debugger_last_breakpoint,
     "fun(): table?"},
    {"debugger_last_callstack", &lua_engine_debugger_last_callstack,
     "fun(): string"},
    {"debugger_last_watch_values", &lua_engine_debugger_last_watch_values,

     "fun(): string"},
    {"on_collision_handler", &lua_engine_on_collision_register,
     "fun(callback: fun(a: Entity?, b: Entity?)): integer?, string?"},
    {"remove_collision_handler", &lua_engine_remove_collision_handler,
     "fun(handler: integer)"},
    {"on_trigger_handler", &lua_engine_on_trigger_register,
     "fun(callback: fun(trigger: Entity?, other: Entity?, phase: "
     "\"enter\"|\"exit\")): integer?, string?"},
    {"remove_trigger_handler", &lua_engine_remove_trigger_handler,
     "fun(handler: integer)"},
    {"set_anim_param", &lua_engine_set_anim_param,
     "fun(entity: Entity, name: string, value: number): boolean"},
    {"on_anim_event_handler", &lua_engine_on_anim_event_register,
     "fun(callback: fun(entity: Entity?, event: string)): integer?, string?"},
    {"remove_anim_event_handler", &lua_engine_remove_anim_event_handler,

     "fun(handler: integer)"},
    {"save_data", &lua_engine_save_data,
     "fun(data: table<string, number|string|boolean>, slot?: string): boolean"},
    {"load_data", &lua_engine_load_data,
     "fun(slot?: string): table<string, number|string|boolean>?, string"},
    {"discard_save", &lua_engine_discard_save, "fun(slot?: string): boolean"},
    {"list_saves", &lua_engine_list_saves, "fun(): table[]"},
    {"get_save_limit", &lua_engine_get_save_limit, "fun(): integer"},
    {"set_timeout", &lua_engine_set_timeout,
     "fun(callback: function, seconds: number): integer?"},
    {"set_interval", &lua_engine_set_interval,
     "fun(callback: function, seconds: number): integer?"},
    {"cancel_timer", &lua_engine_cancel_timer, "fun(timer: integer)"},
    {"start_coroutine", &lua_engine_start_coroutine,
     "fun(body: function, ...: any): integer?, string?"},
    {"wait", &lua_engine_wait, "fun(seconds?: number)"},
    {"wait_frames", &lua_engine_wait_frames, "fun(count?: integer)"},
    {"wait_until", &lua_engine_wait_until, "fun(condition: fun(): boolean)"},
    {"require", &lua_engine_require, "fun(path: string): any"},
    // Declared with an overload per script property (lua_definitions.cpp).
    {"get_property", &lua_engine_get_property, nullptr},
    {"persist", &lua_engine_persist, "fun(key: string, value: any)"},
    {"restore", &lua_engine_restore, "fun(key: string): any"},
};

void register_engine_bindings(lua_State *state) noexcept {
  lua_newtable(state);
  register_script_functions(state, kEngineFunctions);

  register_entity_lifecycle_bindings(state);
  register_body_bindings(state);
  register_mesh_material_bindings(state);
  register_render_layer_bindings(state);
  register_physics_bindings(state);
  register_navigation_bindings(state);
  register_input_bindings(state);
  register_camera_bindings(state);
  register_audio_bindings(state);
  register_effects_bindings(state);
  register_light_bindings(state);
  register_component_view_bindings(state);
  register_random_bindings(state);
  register_scene_bindings(state);
  register_asset_bindings(state);
  register_entity_pool_bindings(state);
  register_generated_bindings(state);

  lua_setglobal(state, "engine");
  register_service_namespaces(state);
}

/// Sandbox `load`: forwards to the base library's load (upvalue 1) with the
/// mode forced to "t", so precompiled bytecode is refused with Lua's own
/// "attempt to load a binary chunk" error whatever mode the caller named.
/// Lua's undumper trusts its input, so bytecode is never a safe chunk
/// source for author content. The chunk and chunkname pass through; an
/// explicit env (argument 4) is forwarded when the caller supplied one,
/// and otherwise the chunk gets its caller's namespace.
int text_only_load(lua_State *state) noexcept {
  const int argCount = lua_gettop(state);
  lua_settop(state, 4);
  lua_pushvalue(state, lua_upvalueindex(1));
  lua_pushvalue(state, 1);
  lua_pushvalue(state, 2);
  lua_pushliteral(state, "t");
  // A chunk given no environment runs in its caller's namespace, as Lua's
  // load gives it the caller's global table, and never in the shared API.
  if (argCount >= 4) {
    lua_pushvalue(state, 4);
  } else if (!push_running_namespace(state, 1)) {
    push_script_namespace(state);
  }
  lua_call(state, 4, LUA_MULTRET);
  return lua_gettop(state) - 4;
}

/// Lua's print, sent to the log: the editor's Log panel and the log file
/// show it, as Unity's print reaches the Console and Godot's the Output
/// panel. The stock print wrote to stdout, which an editor started as a
/// GUI program has none of. Arguments are joined with tabs through
/// tostring, as the stock one joins them, after the caller's file:line.
int lua_print_to_log(lua_State *state) noexcept {
  const int count = lua_gettop(state);
  luaL_Buffer buffer;
  luaL_buffinit(state, &buffer);
  lua_Debug caller{};
  if ((lua_getstack(state, 1, &caller) != 0) &&
      (lua_getinfo(state, "Sl", &caller) != 0) && (caller.currentline > 0)) {
    lua_pushfstring(state, "%s:%d: ", caller.short_src, caller.currentline);
    luaL_addvalue(&buffer);
  }
  for (int i = 1; i <= count; ++i) {
    if (i > 1) {
      luaL_addchar(&buffer, '\t');
    }
    luaL_tolstring(state, i, nullptr);
    luaL_addvalue(&buffer);
  }
  luaL_pushresult(&buffer);
  core::log_message(core::LogLevel::Info, "scripting", lua_tostring(state, -1));
  return 0;
}

/// Protected trampoline: opens the safe library set and registers bindings.
int open_libraries_trampoline(lua_State *state) noexcept {
  luaL_requiref(state, LUA_GNAME, luaopen_base, 1);
  lua_pop(state, 1);
  lua_pushcfunction(state, &lua_print_to_log);
  lua_setglobal(state, "print");
  // The base library's file loaders open OS paths straight through libc,
  // outside every VFS jail check, so the sandbox keeps only the string
  // loader, and that one text-only.
  lua_pushnil(state);
  lua_setglobal(state, "dofile");
  lua_pushnil(state);
  lua_setglobal(state, "loadfile");
  lua_getglobal(state, "load");
  lua_pushcclosure(state, &text_only_load, 1);
  lua_setglobal(state, "load");
  luaL_requiref(state, LUA_COLIBNAME, luaopen_coroutine, 1);
  install_hooked_coroutine_library(state);
  lua_pop(state, 1);
  luaL_requiref(state, LUA_TABLIBNAME, luaopen_table, 1);
  lua_pop(state, 1);
  luaL_requiref(state, LUA_STRLIBNAME, luaopen_string, 1);
  lua_pop(state, 1);
  luaL_requiref(state, LUA_MATHLIBNAME, luaopen_math, 1);
  lua_pop(state, 1);
  // The transcendentals go through the deterministic scalar set, never
  // the C library, so script-driven state matches across platforms.
  install_deterministic_math(state);
  // math.random and math.randomseed become the engine stream, so a
  // script reaching for either by habit still gets a reproducible
  // draw instead of an operating-system seeded one.
  install_engine_random_over_math(state);
  // The interpolation laws and the vector and rotation values the math
  // library owns, so scripts blend and turn as engine code does.
  install_interpolation_math(state);
  install_math_values(state);
  luaL_requiref(state, LUA_UTF8LIBNAME, luaopen_utf8, 1);
  lua_pop(state, 1);
  register_engine_bindings(state);
  // Last: every script gets a namespace of its own over this API, which
  // no script may change for another.
  seal_shared_api(state);
  return 0;
}

/// Modification time of a script (a watched script, an entity or a
/// required module) read where its chunk is loaded from: through the mount
/// when the path is mounted, so a script under a content root away from
/// the cwd, as every opened project's is, hot-reloads like one beside it.
std::int64_t script_file_mtime_ns(const char *path) noexcept {
  g_scriptMtimeReads.count();
  char osPath[1024] = {};
  if (!resolve_script_os_path(path, osPath, sizeof(osPath))) {
    return 0;
  }
  return core::file_mtime_ns(osPath);
}

} // namespace

/// Accounting lua_Alloc: capped, wrap-safe, counted from creation.
void *scripting_lua_alloc(void * /*ud*/, void *ptr, std::size_t osize,
                          std::size_t nsize) noexcept {
  if (ptr == nullptr) {
    osize = 0U;
  }
  if (nsize == 0U) {
    if (osize > 0U) {
      g_memoryUsed = (g_memoryUsed >= osize) ? (g_memoryUsed - osize) : 0U;
      core::mem_tracker_free(core::MemTag::Scripting, osize);
    }
    std::free(ptr);
    return nullptr;
  }
  if (nsize > osize) {
    const std::size_t growth = nsize - osize;
    const std::size_t headroom =
        std::numeric_limits<std::size_t>::max() - g_memoryUsed;
    if ((g_memoryLimit != 0U) &&
        ((growth > headroom) || ((g_memoryUsed + growth) > g_memoryLimit))) {
      return nullptr;
    }
    void *newPtr = std::realloc(ptr, nsize);
    if (newPtr != nullptr) {
      g_memoryUsed = (growth > headroom)
                         ? std::numeric_limits<std::size_t>::max()
                         : (g_memoryUsed + growth);
      core::mem_tracker_alloc(core::MemTag::Scripting, growth);
    }
    return newPtr;
  }
  void *newPtr = std::realloc(ptr, nsize);
  if (newPtr != nullptr) {
    const std::size_t freed = osize - nsize;
    g_memoryUsed = (g_memoryUsed >= freed) ? (g_memoryUsed - freed) : 0U;
    core::mem_tracker_free(core::MemTag::Scripting, freed);
  }
  return newPtr;
}

float bindable_delta_time() noexcept {
  return static_cast<float>(g_clock.deltaSeconds);
}

float bindable_elapsed_time() noexcept {
  return static_cast<float>(g_clock.simulationSeconds);
}

int bindable_frame_count() noexcept {
  return static_cast<int>(g_clock.frameIndex);
}

int bindable_get_entity_count() noexcept {
  if (!runtime_bound()) {
    return 0;
  }
  return static_cast<int>(
      runtime_binding().worldServices->alive_entity_count(runtime_binding().world));
}

float bindable_get_action_value(const char *name) noexcept {
  return (name != nullptr) ? core::action_value(name) : 0.0F;
}

float bindable_get_axis_value(const char *name) noexcept {
  return (name != nullptr) ? core::axis_value(name) : 0.0F;
}

bool bindable_is_alive(std::uint64_t entity) noexcept {
  if (!runtime_bound()) {
    return false;
  }
  runtime::Entity decoded{};
  return decode_entity_handle_value(entity, &decoded) &&
         runtime_binding().worldServices->is_alive(runtime_binding().world, decoded);
}

bool bindable_has_light(std::uint64_t entity) noexcept {
  if (!runtime_bound()) {
    return false;
  }
  runtime::Entity decoded{};
  if (!decode_entity_handle_value(entity, &decoded) ||
      !runtime_binding().worldServices->is_alive(runtime_binding().world, decoded)) {
    return false;
  }
  return runtime_binding().worldServices->has_light_component(
      runtime_binding().world, decoded);
}

void bindable_set_master_volume(float volume) noexcept {
  if ((runtime_binding().services != nullptr) &&
      (runtime_binding().audioServices->set_master_volume != nullptr)) {
    runtime_binding().audioServices->set_master_volume(volume);
  }
}

void bindable_stop_all_sounds() noexcept {
  if ((runtime_binding().services != nullptr) &&
      (runtime_binding().audioServices->stop_all_sounds != nullptr)) {
    runtime_binding().audioServices->stop_all_sounds();
  }
}

/// Initializes the scripting system. Only safe Lua libraries are opened
/// (base, coroutine, table, string, math, utf8) — io, os, debug, and
/// package are excluded so untrusted game scripts cannot touch the file
/// system or execute system commands — and the accounting allocator is
/// active from state creation, so registration runs under pcall to keep
/// cap-induced allocation failure recoverable.
bool initialize_scripting() noexcept {
  if (lua_state() != nullptr) {
    return true;
  }

  lua_State *state = initialize_lua_state();
  if (state == nullptr) {
    core::log_message(core::LogLevel::Error, "scripting",
                      "failed to create Lua state");
    return false;
  }
  lua_atpanic(state, &scripting_lua_panic);
  set_debug_lua_state(state);
  configure_entity_script_bindings(
      state,
      EntityScriptBindingCallbacks{&push_entity_handle, &log_lua_error,
                                   &refresh_lua_hook, &script_file_mtime_ns,
                                   &check_script_property_overrides});

  lua_pushcfunction(state, &open_libraries_trampoline);
  if (lua_pcall(state, 0, 0, 0) != LUA_OK) {
    lua_pop(state, 1);
    core::log_message(core::LogLevel::Error, "scripting",
                      "failed to open Lua libraries (memory limit too low?)");
    shutdown_scripting();
    return false;
  }
  register_console_commands();

  refresh_lua_hook();
  return true;
}

/// Shuts down the owning system for scripting: the run-scoped state goes
/// first, while the VM is still alive to release its references, then the
/// VM and the aliases that belong to whoever destroyed it.
void shutdown_scripting() noexcept {
  reset_run_state();
  if (lua_state() != nullptr) {
    shutdown_lua_state();
  }

  g_memoryUsed = 0U;
  clear_runtime_binding();
  reset_debug_bindings();
  set_debug_lua_state(nullptr);
  // Cleared here rather than in reset_entity_script_bindings: that reset
  // also runs between runs, while the VM lives on and the alias must
  // survive. The alias belongs to whoever destroyed the VM, so it is
  // cleared beside the sibling debug alias, after shutdown_lua_state.
  clear_entity_script_bindings();
}

/// Resets run-scoped scripting state without touching the VM, the debug/DAP
/// hooks, or the runtime binding (their owners tear those down separately).
void reset_run_state() noexcept {
  lua_State *state = lua_state();
  clear_touch_gesture_callbacks(state);
  if (state != nullptr) {
    clear_persist_bindings(state);
    reset_entity_script_bindings();
    clear_lua_timer_bindings(state);
    clear_collision_handlers(state);
    clear_trigger_handlers(state);
    clear_anim_event_handlers(state);
    clear_lua_coroutines(state);
  }
  reset_mesh_material_bindings();
  reset_entity_argument_reports();
  reset_script_property_reports();
  clear_deferred_mutations();
  reset_scene_bindings();
  reset_entity_pool_bindings();
  reset_game_bindings();
  reset_clock_bindings();
  for (WatchedScript &watchedScript : g_watchedScripts) {
    watchedScript = {};
  }
  g_watchedScriptCount = 0U;
}

void dispatch_physics_callbacks(const core::Entity *pairData,
                                std::size_t pairCount) noexcept {
  PROFILE_SCOPE("collision-callbacks");
  dispatch_collision_handlers(lua_state(), pairData, pairCount,
                              push_entity_handle);
}

void dispatch_trigger_callbacks(const core::Entity *pairData,
                                const std::uint8_t *entered,
                                std::size_t eventCount) noexcept {
  PROFILE_SCOPE("trigger-callbacks");
  dispatch_trigger_handlers(lua_state(), pairData, entered, eventCount,
                            push_entity_handle);
}

void dispatch_animation_event_callbacks() noexcept {
  PROFILE_SCOPE("animation-callbacks");
  dispatch_anim_event_handlers();
}

void set_simulation_clock(const core::SimulationClock &clock) noexcept {
  // A new frame index is the frame boundary the shared per-frame Lua
  // instruction budget is measured against.
  const bool frameBoundary = (clock.frameIndex != g_clock.frameIndex);
  g_clock = clock;
  if (frameBoundary) {
    refill_debug_instruction_budget();
  }
}

void dispatch_timers() noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  PROFILE_SCOPE("timers");
  dispatch_lua_timers(lua_state());
}

// Scene transitions reset the World's TimerManager (reset_world/load_scene)
// but that layer cannot reach the scripting-side Lua registry refs, which
// would otherwise stay pinned, retaining closures (and any old-world entity
// handles their upvalues captured) past the outgoing scene's lifetime. The
// engine pipeline calls this at the same transition point as
// clear_coroutines() so no stale timer ref survives into the replacement
// world.
void clear_timers() noexcept { clear_lua_timer_bindings(lua_state()); }

void tick_coroutines() noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  PROFILE_SCOPE("coroutines");
  // Ticks, not rendered frames: engine.wait_frames(n) waits n fixed
  // simulation steps, so a coroutine resumes at the same point in the
  // simulation whatever the frame rate (docs/decisions/0019).
  tick_lua_coroutines(lua_state(),
                      static_cast<float>(g_clock.simulationSeconds),
                      g_clock.tickIndex, log_lua_error, arm_debug_lua_hook);
}

void clear_coroutines() noexcept { clear_lua_coroutines(lua_state()); }

// Entity pools created from Lua are retired at every scene transition,
// not only at VM shutdown: otherwise each transition that used the pool
// API would leak one of the fixed 16 slots and leave any pool id a script
// still held pointing at a slot whose world content had moved on. The
// engine pipeline calls this at the same transition point as
// clear_coroutines(); the returned pool ids carry the creating world's
// content epoch (entity_pool_bindings.cpp), so a stale id from before the
// reset is rejected instead of aliasing a same-numbered replacement pool.
void clear_entity_pools() noexcept { reset_entity_pool_bindings(); }

/// Adds a script to the hot-reload watch table (or refreshes its mtime when
/// already watched). Watching a new file no longer drops earlier watches;
/// the table is capped and overflow is logged.
void watch_script_file(const char *path) noexcept {
  if ((path == nullptr) || (path[0] == '\0')) {
    return;
  }
  // The watch table re-reads the file on change, so it keeps to the jail
  // every other script path does.
  if (!script_path_in_jail(path, "watch_script_file")) {
    return;
  }

  for (std::size_t i = 0U; i < g_watchedScriptCount; ++i) {
    if (std::strcmp(g_watchedScripts[i].path, path) == 0) {
      g_watchedScripts[i].mtime = script_file_mtime_ns(path);
      return;
    }
  }

  if (g_watchedScriptCount >= kMaxWatchedScripts) {
    core::log_message(core::LogLevel::Warning, "scripting",
                      "script watch table full; hot reload not tracking file");
    return;
  }

  WatchedScript &entry = g_watchedScripts[g_watchedScriptCount];
  if (!copy_path_strict(entry.path, sizeof(entry.path), path,
                        "watch_script_file")) {
    return;
  }
  entry.mtime = script_file_mtime_ns(path);
  ++g_watchedScriptCount;
}

/// Polls every watched script and reloads the ones whose mtime changed.
void check_script_reload() noexcept {
  for (std::size_t i = 0U; i < g_watchedScriptCount; ++i) {
    WatchedScript &entry = g_watchedScripts[i];
    const std::int64_t mtime = script_file_mtime_ns(entry.path);
    if ((mtime == 0) || (mtime == entry.mtime)) {
      continue;
    }

    const std::int64_t previousMtime = entry.mtime;
    entry.mtime = mtime;
    core::log_message(core::LogLevel::Info, "scripting",
                      "hot-reloading script");
    lua_State *state = lua_state();
    const ReloadOutcome outcome =
        ((state != nullptr) &&
         protected_load_host_chunk(state, entry.path, "hot_reload"))
            ? run_chunk_as_reload(state, "hot_reload", 0, nullptr, nullptr)
            : ReloadOutcome::RolledBack;
    if ((outcome == ReloadOutcome::Committed) ||
        (outcome == ReloadOutcome::CommitFailed)) {
      note_script_reloaded(entry.path);
    }
    switch (outcome) {
    case ReloadOutcome::Committed:
      break;
    case ReloadOutcome::Busy:
      // Nothing ran: the next poll tries this save again.
      entry.mtime = previousMtime;
      break;
    case ReloadOutcome::RolledBack:
      core::log_message(core::LogLevel::Warning, "scripting",
                        "hot-reload failed; keeping previous version");
      break;
    case ReloadOutcome::CommitFailed:
      core::log_message(core::LogLevel::Error, "scripting",
                        "hot-reload committed; some of its effects did not "
                        "apply");
      break;
    }
  }
}

// --- Sandbox limits ---

/// Sets the requested value for instruction limit.
void set_instruction_limit(int limit) noexcept {
  set_debug_instruction_limit(limit);
  refresh_lua_hook();
}

/// Sets the requested value for memory limit.
void set_memory_limit(std::size_t limit) noexcept { g_memoryLimit = limit; }

std::size_t get_memory_used() noexcept { return g_memoryUsed; }

#if defined(ENGINE_TEST_HOOKS)
const core::SimulationClock &simulation_clock() noexcept { return g_clock; }

std::size_t get_memory_limit() noexcept { return g_memoryLimit; }

std::size_t watched_script_count() noexcept { return g_watchedScriptCount; }

std::uint64_t entity_script_mtime_polls() noexcept {
  return g_scriptMtimeReads.total();
}
#endif

} // namespace engine::scripting

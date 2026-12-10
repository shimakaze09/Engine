// The Lua side of engine timers: the registry ref each timer's callback
// holds, firing it, and releasing refs when a timer is cancelled, the run
// ends or the VM resets. Below the timer bindings and the hot-reload
// scope, which both cancel timers through it.

#include "lua_timers.h"

#include "binding_util.h"
#include "lua_state.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

#include <cstddef>

#include "runtime_binding.h"
#include "engine/scripting/services/timer_services.h"

namespace engine::scripting {
namespace {

/// Timer ids are opaque bridge values; zero never names a timer.
using TimerId = std::uint32_t;
constexpr TimerId kInvalidTimerId = 0U;
constexpr std::size_t kMaxTimerRefs = kMaxTimerSlots;
/// Owns one Lua callback registry ref for an exact timer generation.
struct LuaTimerRef final {
  TimerId ownerId = kInvalidTimerId;
  int registryRef = LUA_NOREF;
};

LuaTimerRef g_timerLuaRefs[kMaxTimerRefs];
bool g_timerRefsInit = false;

/// Initializes Lua timer reference storage on first use.
void ensure_timer_refs_init() noexcept {
  if (g_timerRefsInit) {
    return;
  }

  for (auto &timerRef : g_timerLuaRefs) {
    timerRef = LuaTimerRef{};
  }
  g_timerRefsInit = true;
}

/// Returns the state timer refs are released on and callbacks dispatched
/// on. Never the calling thread.
///
/// `set_timeout` and `set_interval` are reachable from inside a coroutine —
/// `start_lua_coroutine` resumes immediately, so a binding called there
/// receives the coroutine's thread — and that thread may be suspended, or
/// finished and collected, by the time the timer fires or its ref is
/// released. Registry refs are VM-global, so the main state can release any
/// of them, and dispatching there never resumes a suspended coroutine's
/// stack. The argument is used only before the VM records a main state.
lua_State *timer_main_state(lua_State *fallbackState) noexcept {
  lua_State *mainState = current_lua_state();
  return (mainState != nullptr) ? mainState : fallbackState;
}

/// Releases one Lua timer callback ref and clears its timer ownership.
void release_timer_ref(LuaTimerRef &timerRef, lua_State *state) noexcept {
  if ((state != nullptr) && (timerRef.registryRef != LUA_NOREF)) {
    luaL_unref(state, LUA_REGISTRYINDEX, timerRef.registryRef);
  }
  timerRef = LuaTimerRef{};
}

/// Carries one fired timer callback ref into the protected trampoline.
struct TimerCallArgs final {
  int registryRef = LUA_NOREF;
};

/// Protected trampoline: resolves the timer callback ref and calls it.
int timer_call_trampoline(lua_State *state) noexcept {
  auto *args = static_cast<TimerCallArgs *>(lua_touserdata(state, 1));
  lua_rawgeti(state, LUA_REGISTRYINDEX, args->registryRef);
  if (lua_isfunction(state, -1) == 0) {
    return 0;
  }
  lua_call(state, 0, 0);
  return 0;
}

} // namespace

/// Invokes a Lua callback for a fired runtime timer.
void lua_timer_callback(std::uint32_t id, void *userData) noexcept {
  (void)userData;
  lua_State *const mainState = timer_main_state(nullptr);
  if ((mainState == nullptr) || (id == kInvalidTimerId) || !runtime_bound()) {
    return;
  }

  const TimerServices &services = *runtime_binding().timerServices;
  runtime::World *const world = runtime_binding().world;
  const std::size_t slot = services.timer_slot_for_id(world, id);
  bool wasRepeating = false;
  bool wasActive = false;
  if ((slot >= kMaxTimerRefs) ||
      !services.timer_slot_state(world, slot, &wasRepeating, &wasActive)) {
    return;
  }

  const LuaTimerRef firedRef = g_timerLuaRefs[slot];
  if ((firedRef.ownerId != id) || (firedRef.registryRef == LUA_NOREF)) {
    return;
  }

  TimerCallArgs args{};
  args.registryRef = firedRef.registryRef;
  static_cast<void>(protected_engine_dispatch(mainState, &timer_call_trampoline,
                                              &args, 0, "timer"));

  if (!runtime_bound()) {
    return;
  }

  bool repeatNow = false;
  bool activeNow = false;
  const bool stillCurrent =
      (services.timer_slot_for_id(world, id) == slot) &&
      services.timer_slot_state(world, slot, &repeatNow, &activeNow) &&
      activeNow;
  if (!wasRepeating || !stillCurrent) {
    LuaTimerRef &currentRef = g_timerLuaRefs[slot];
    if (currentRef.ownerId == id) {
      release_timer_ref(currentRef, mainState);
    }
  }
}

std::size_t lua_timer_capacity() noexcept { return kMaxTimerRefs; }

void release_lua_timer_slot(lua_State *state, std::size_t slot) noexcept {
  ensure_timer_refs_init();
  if (slot < kMaxTimerRefs) {
    release_timer_ref(g_timerLuaRefs[slot], timer_main_state(state));
  }
}

void take_lua_timer_callback(lua_State *state, std::size_t slot,
                             std::uint32_t timerId) noexcept {
  if (slot >= kMaxTimerRefs) {
    return;
  }
  // The callback is on the calling thread's stack, so the ref is taken
  // there; the resulting registry ref is VM-global and is released from
  // the main state.
  lua_pushvalue(state, 1);
  g_timerLuaRefs[slot].ownerId = timerId;
  g_timerLuaRefs[slot].registryRef = luaL_ref(state, LUA_REGISTRYINDEX);
}

void cancel_lua_timer(std::uint32_t timerId) noexcept {
  if ((timerId == kInvalidTimerId) || !runtime_bound()) {
    return;
  }
  const TimerServices &services = *runtime_binding().timerServices;
  runtime::World *const world = runtime_binding().world;
  const std::size_t slot = services.timer_slot_for_id(world, timerId);
  if (slot >= kMaxTimerRefs) {
    return;
  }

  services.timer_cancel(world, timerId);
  lua_State *refState = timer_main_state(nullptr);
  LuaTimerRef &timerRef = g_timerLuaRefs[slot];
  if (timerRef.ownerId == timerId) {
    release_timer_ref(timerRef, refState);
  }
}

void clear_lua_timer_bindings(lua_State *fallbackState) noexcept {
  ensure_timer_refs_init();

  lua_State *refState = timer_main_state(fallbackState);
  for (auto &timerRef : g_timerLuaRefs) {
    release_timer_ref(timerRef, refState);
  }

  if (runtime_bound()) {
    runtime_binding().timerServices->timer_clear(runtime_binding().world);
  }
}

std::size_t active_lua_timer_ref_count() noexcept {
  ensure_timer_refs_init();
  std::size_t count = 0U;
  for (const auto &timerRef : g_timerLuaRefs) {
    if (timerRef.registryRef != LUA_NOREF) {
      ++count;
    }
  }
  return count;
}

void advance_lua_timers(lua_State *state, float deltaSeconds) noexcept {
  if ((state == nullptr) || !runtime_bound()) {
    return;
  }
  ensure_timer_refs_init();
  static_cast<void>(runtime_binding().timerServices->timer_advance(
      runtime_binding().world, deltaSeconds));
}

void dispatch_lua_timers(lua_State *state) noexcept {
  if ((state == nullptr) || !runtime_bound()) {
    return;
  }

  ensure_timer_refs_init();
  static_cast<void>(
      runtime_binding().timerServices->timer_dispatch(runtime_binding().world));
}

} // namespace engine::scripting

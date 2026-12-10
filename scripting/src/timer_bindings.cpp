// The Lua entry points that set and cancel engine timers: each asks the
// hot-reload scope whether to act now, record, hold or refuse, then acts
// through the timer manager and lua_timers.

#include "timer_bindings.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

#include <cstddef>
#include <cstdint>

#include "engine/core/logging.h"
#include "reload_transaction.h"
#include "runtime_binding.h"
#include "engine/scripting/services/timer_services.h"

namespace engine::scripting {
namespace {

/// Timer ids are opaque bridge values; zero never names a timer.
using TimerId = std::uint32_t;
constexpr TimerId kInvalidTimerId = 0U;

/// Registers a Lua timer callback in the current world's timer manager.
TimerId register_lua_timer(lua_State *state, float seconds,
                           bool repeat) noexcept {
  if (!runtime_bound() ||
      (reload_staging(ReloadEffect::TimerCreate) == ReloadStaging::Refused)) {
    return kInvalidTimerId;
  }

  const TimerServices &services = *runtime_binding().timerServices;
  runtime::World *const world = runtime_binding().world;
  const TimerId id =
      services.timer_set(world, seconds, repeat, &lua_timer_callback, nullptr);
  if (id == kInvalidTimerId) {
    return id;
  }

  const std::size_t slot = services.timer_slot_for_id(world, id);
  if (slot >= lua_timer_capacity()) {
    services.timer_cancel(world, id);
    return kInvalidTimerId;
  }

  release_lua_timer_slot(state, slot);
  reload_note_timer_created(id);
  take_lua_timer_callback(state, slot, id);
  return id;
}

} // namespace

int lua_engine_set_timeout(lua_State *state) noexcept {
  if (!lua_isfunction(state, 1) || !lua_isnumber(state, 2)) {
    lua_pushnil(state);
    return 1;
  }

  const float seconds = static_cast<float>(lua_tonumber(state, 2));
  const TimerId id = register_lua_timer(state, seconds, false);
  if (id == kInvalidTimerId) {
    lua_pushnil(state);
    return 1;
  }

  lua_pushinteger(state, static_cast<lua_Integer>(id));
  return 1;
}

int lua_engine_set_interval(lua_State *state) noexcept {
  if (!lua_isfunction(state, 1) || !lua_isnumber(state, 2)) {
    lua_pushnil(state);
    return 1;
  }

  const float seconds = static_cast<float>(lua_tonumber(state, 2));
  const TimerId id = register_lua_timer(state, seconds, true);
  if (id == kInvalidTimerId) {
    lua_pushnil(state);
    return 1;
  }

  lua_pushinteger(state, static_cast<lua_Integer>(id));
  return 1;
}

int lua_engine_cancel_timer(lua_State *state) noexcept {
  if (!lua_isnumber(state, 1) || !runtime_bound()) {
    return 0;
  }

  const auto id = static_cast<TimerId>(lua_tointeger(state, 1));
  if (id == kInvalidTimerId) {
    return 0;
  }
  switch (reload_staging(ReloadEffect::TimerCancel)) {
  case ReloadStaging::None:
    cancel_lua_timer(id);
    break;
  case ReloadStaging::Staged:
    reload_hold_timer_cancel(id);
    break;
  case ReloadStaging::Refused:
    core::log_message(core::LogLevel::Warning, "scripting",
                      "cancel_timer refused: the hot reload holds no more");
    break;
  }
  return 0;
}

} // namespace engine::scripting

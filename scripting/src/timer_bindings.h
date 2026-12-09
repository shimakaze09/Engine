// The Lua entry points that set and cancel engine timers. Each asks the
// hot-reload scope first, then acts through lua_timers.h, which this
// header includes for the per-frame timer calls.

#pragma once

#include "lua_timers.h"

struct lua_State;

namespace engine::scripting {

/// Lua binding: Lua engine.set_timeout(callback, seconds).
int lua_engine_set_timeout(lua_State *state) noexcept;
/// Lua binding: Lua engine.set_interval(callback, seconds).
int lua_engine_set_interval(lua_State *state) noexcept;
/// Lua binding: Lua engine.cancel_timer(timer_id).
int lua_engine_cancel_timer(lua_State *state) noexcept;

} // namespace engine::scripting

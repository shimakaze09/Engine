// The Lua side of engine timers: the registry ref each timer's callback
// holds, firing it, and releasing refs when a timer is cancelled, the run
// ends or the VM resets. Main thread only, like the VM.

#pragma once

#include <cstddef>
#include <cstdint>

struct lua_State;

namespace engine::scripting {

/// The timer callback the runtime's timer manager calls when a Lua timer
/// fires: calls the Lua function the timer holds, and releases its ref
/// once a one-shot has fired or the timer is gone.
void lua_timer_callback(std::uint32_t id, void *userData) noexcept;
/// Timer slots that can hold a Lua callback.
std::size_t lua_timer_capacity() noexcept;
/// Releases whatever callback ref timer slot `slot` still holds.
void release_lua_timer_slot(lua_State *state, std::size_t slot) noexcept;
/// Makes the function at stack index 1 of `state` the callback of timer
/// `timerId` in slot `slot`.
void take_lua_timer_callback(lua_State *state, std::size_t slot,
                             std::uint32_t timerId) noexcept;

/// Cancels one Lua timer by id and releases its callback ref; a no-op for
/// an id that names no live timer.
void cancel_lua_timer(std::uint32_t timerId) noexcept;

/// Releases Lua timer refs and clears the bound world's timers.
void clear_lua_timer_bindings(lua_State *fallbackState) noexcept;

/// Rewires restored Lua timers and advances the current world timer manager.
void advance_lua_timers(lua_State *state, float deltaSeconds) noexcept;
/// Runs the callbacks an advance marked as due.
void dispatch_lua_timers(lua_State *state) noexcept;

/// Count of live Lua registry refs held by timer callbacks (test/production
/// introspection: a scene transition must drain this to zero).
std::size_t active_lua_timer_ref_count() noexcept;

} // namespace engine::scripting

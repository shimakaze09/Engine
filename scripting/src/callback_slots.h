// Declares the table in which one kind of Lua event keeps the callbacks that
// scripts registered for it: the same ids, limit and refusals for collisions,
// triggers and animation events.

#pragma once

struct lua_State;

extern "C" {
#include "lauxlib.h"
}

#include <array>
#include <cstddef>

#include "binding_util.h"

namespace engine::scripting {

/// Callbacks a run may register for one kind of event. Entity scripts have no
/// hook of their own for these events, so every behaviour that reacts to one
/// registers here, and games with more than eight such behaviours exist.
inline constexpr std::size_t kMaxEventCallbacks = 64U;

/// The Lua functions registered for one kind of event. Each is held by a
/// registry reference, and the index of its slot is the id its script gets.
/// Main thread only, as Lua is. It holds nothing once cleared, which must come
/// before the Lua state closes.
class LuaCallbackSlots final {
public:
  /// `apiName` is the engine function that registers a callback and `kind`
  /// names the event in messages. Both are kept, so both must be literals.
  constexpr LuaCallbackSlots(const char *apiName, const char *kind) noexcept
      : m_apiName(apiName), m_kind(kind) {
    m_refs.fill(LUA_NOREF);
  }

  /// Body of the registering binding: takes the function at stack index 1 into
  /// the first free slot and pushes its id, or pushes nil and a reason for an
  /// argument that is no function and for a full table. Refusals by a full
  /// table log one Warning until a callback is taken again. Returns how many
  /// values it pushed.
  int add(lua_State *state) noexcept;

  /// Body of the removing binding: releases the callback whose id is at stack
  /// index 1. Anything that is not the id of one is ignored.
  void remove(lua_State *state) noexcept;

  /// Releases every callback, and warns again at the next full table.
  void clear(lua_State *state) noexcept;

  /// Runs `trampoline` under protection for each callback in id order, with
  /// the callback's reference in `args.handlerRef`; an error in one is logged
  /// and does not keep the others from running. A callback may add or remove
  /// callbacks: one removed before its turn is not run.
  template <typename Args>
  void dispatch(lua_State *state, LuaDispatchFn trampoline,
                Args &args) const noexcept {
    for (std::size_t i = 0U; i < m_refs.size(); ++i) {
      if (m_refs[i] == LUA_NOREF) {
        continue;
      }
      args.handlerRef = m_refs[i];
      static_cast<void>(
          protected_engine_dispatch(state, trampoline, &args, 0, m_apiName));
    }
  }

private:
  const char *m_apiName;
  const char *m_kind;
  std::array<int, kMaxEventCallbacks> m_refs{};
  bool m_fullReported = false;
};

} // namespace engine::scripting

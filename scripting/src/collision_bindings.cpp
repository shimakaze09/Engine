// Owns Lua collision and trigger callback bindings for the Engine scripting
// system.

#include "collision_bindings.h"

#include "binding_util.h"
#include "callback_slots.h"
#include "script_namespaces.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

namespace engine::scripting {
namespace {

LuaCallbackSlots g_collisionHandlers{"on_collision_handler", "collision"};
LuaCallbackSlots g_triggerHandlers{"on_trigger_handler", "trigger"};

/// Carries one collision callback invocation into the protected trampoline.
struct CollisionCallArgs final {
  PushEntityHandleFn pushEntityHandle = nullptr;
  core::Entity entityA{};
  core::Entity entityB{};
  int handlerRef = LUA_NOREF;
};

/// Protected trampoline: resolves one handler (registry ref or the global
/// on_collision fallback), pushes both entity handles, and calls it, so
/// metamethods and allocation failures stay catchable. The handles are
/// pushed from the pair's recorded identities — never re-resolved from an
/// index — so a participant destroyed by an earlier handler in the same
/// dispatch pushes as nil rather than as whatever entity now occupies its
/// recycled index.
int collision_call_trampoline(lua_State *state) noexcept {
  auto *args = static_cast<CollisionCallArgs *>(lua_touserdata(state, 1));
  if (args->handlerRef != LUA_NOREF) {
    lua_rawgeti(state, LUA_REGISTRYINDEX, args->handlerRef);
  } else {
    push_host_global(state, "on_collision");
  }
  if (lua_isfunction(state, -1) == 0) {
    return 0;
  }
  args->pushEntityHandle(state, args->entityA);
  args->pushEntityHandle(state, args->entityB);
  lua_call(state, 2, 0);
  return 0;
}

/// Carries one trigger event into the protected trampoline.
struct TriggerCallArgs final {
  PushEntityHandleFn pushEntityHandle = nullptr;
  core::Entity trigger{};
  core::Entity other{};
  bool entered = false;
  int handlerRef = LUA_NOREF;
};

/// Protected trampoline for one trigger handler: pushes the recorded
/// identities and the phase name, so a stale participant arrives as nil.
int trigger_call_trampoline(lua_State *state) noexcept {
  auto *args = static_cast<TriggerCallArgs *>(lua_touserdata(state, 1));
  lua_rawgeti(state, LUA_REGISTRYINDEX, args->handlerRef);
  if (lua_isfunction(state, -1) == 0) {
    return 0;
  }
  args->pushEntityHandle(state, args->trigger);
  args->pushEntityHandle(state, args->other);
  if (args->entered) {
    lua_pushliteral(state, "enter");
  } else {
    lua_pushliteral(state, "exit");
  }
  lua_call(state, 3, 0);
  return 0;
}

} // namespace

int lua_engine_on_collision_register(lua_State *state) noexcept {
  return g_collisionHandlers.add(state);
}

int lua_engine_remove_collision_handler(lua_State *state) noexcept {
  g_collisionHandlers.remove(state);
  return 0;
}

void clear_collision_handlers(lua_State *state) noexcept {
  g_collisionHandlers.clear(state);
}

int lua_engine_on_trigger_register(lua_State *state) noexcept {
  return g_triggerHandlers.add(state);
}

int lua_engine_remove_trigger_handler(lua_State *state) noexcept {
  g_triggerHandlers.remove(state);
  return 0;
}

void clear_trigger_handlers(lua_State *state) noexcept {
  g_triggerHandlers.clear(state);
}

void dispatch_collision_handlers(lua_State *state,
                                 const core::Entity *pairData,
                                 std::size_t pairCount,
                                 PushEntityHandleFn pushEntityHandle) noexcept {
  if ((state == nullptr) || (pairData == nullptr) || (pairCount == 0U) ||
      (pushEntityHandle == nullptr)) {
    return;
  }

  for (std::size_t i = 0U; i < pairCount; ++i) {
    CollisionCallArgs args{};
    args.pushEntityHandle = pushEntityHandle;
    args.entityA = pairData[i * 2U];
    args.entityB = pairData[i * 2U + 1U];

    g_collisionHandlers.dispatch(state, &collision_call_trampoline, args);

    args.handlerRef = LUA_NOREF;
    static_cast<void>(protected_engine_dispatch(
        state, &collision_call_trampoline, &args, 0, "on_collision"));
  }
}

void dispatch_trigger_handlers(lua_State *state, const core::Entity *pairData,
                               const std::uint8_t *entered,
                               std::size_t eventCount,
                               PushEntityHandleFn pushEntityHandle) noexcept {
  if ((state == nullptr) || (pairData == nullptr) || (entered == nullptr) ||
      (eventCount == 0U) || (pushEntityHandle == nullptr)) {
    return;
  }

  for (std::size_t i = 0U; i < eventCount; ++i) {
    TriggerCallArgs args{};
    args.pushEntityHandle = pushEntityHandle;
    args.trigger = pairData[i * 2U];
    args.other = pairData[(i * 2U) + 1U];
    args.entered = entered[i] != 0U;
    g_triggerHandlers.dispatch(state, &trigger_call_trampoline, args);
  }
}

} // namespace engine::scripting

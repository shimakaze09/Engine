// Declares private Lua entity script module cache bindings.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/entity.h"
#include "engine/scripting/services/service_types.h"

struct lua_State;

namespace engine::scripting {

using EntityScriptPushEntityHandleFn =
    void (*)(lua_State *state, core::Entity entity) noexcept;
using EntityScriptLogLuaErrorFn = void (*)(const char *context) noexcept;
using EntityScriptRefreshLuaHookFn = void (*)() noexcept;
using EntityScriptFileMtimeFn = std::int64_t (*)(const char *path) noexcept;
/// Called as the behaviour at `behaviour` of `entity`, running the script
/// at `path`, begins play, before its on_begin_play.
using EntityScriptBeginBehaviourFn =
    void (*)(core::Entity entity, const char *path,
             std::size_t behaviour) noexcept;

/// Stores callbacks supplied by scripting.cpp for entity script dispatch.
struct EntityScriptBindingCallbacks final {
  EntityScriptPushEntityHandleFn pushEntityHandle = nullptr;
  EntityScriptLogLuaErrorFn logLuaError = nullptr;
  EntityScriptRefreshLuaHookFn refreshLuaHook = nullptr;
  EntityScriptFileMtimeFn fileMtime = nullptr;
  EntityScriptBeginBehaviourFn beginBehaviour = nullptr;
};

/// Binds the Lua state and callback hooks used by entity script modules,
/// and installs the deferred queue's destroy hook.
void configure_entity_script_bindings(
    lua_State *state, const EntityScriptBindingCallbacks &callbacks) noexcept;

/// Clears the Lua state alias and callbacks installed by configure. Called
/// by the VM's owner as it destroys the VM: every entry point here guards
/// on the alias, so clearing it turns a post-shutdown call into a no-op
/// instead of a dispatch into the freed lua_State. Distinct from
/// reset_entity_script_bindings, which clears run-scoped cache state while
/// the VM stays alive.
void clear_entity_script_bindings() noexcept;

/// Lua binding: Lua engine.require(path).
int lua_engine_require(lua_State *state) noexcept;

/// Pushes the module table the script at `path` returned, loading it when
/// the cache does not hold it yet; false, with nothing pushed, when it
/// does not load.
bool push_entity_script_module(lua_State *state, const char *path) noexcept;

/// The script path of the behaviour whose hook is running, when that hook
/// belongs to `entity`; nullptr outside a hook or for another entity.
const char *running_hook_script(core::Entity entity) noexcept;

/// Clears cached entity script modules and hot-reload state.
void reset_entity_script_bindings() noexcept;

/// Fires on_end_play for the entity and its alive transform subtree
/// (descendants first) for members that received begin_play. Installed as
/// the deferred queue's destroy hook while a VM is configured, so it runs
/// before every script-initiated destroy, immediate or flushed.
void dispatch_entity_subtree_end_play(runtime::World *world,
                                      runtime::Entity entity) noexcept;

} // namespace engine::scripting

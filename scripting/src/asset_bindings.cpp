// Implements asset and prefab Lua bindings (prefab save/instantiate, async
// asset loads, script components)
// for the scripting module. Split out of scripting.cpp (REVIEW_FINDINGS A3).

#include "asset_bindings.h"
#include "script_function.h"

#include "binding_util.h"
#include "deferred_mutations.h"
#include "entity_handle.h"
#include "lua_state.h"
#include "reload_transaction.h"
#include "runtime_binding.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>

#include "engine/core/logging.h"
#include "engine/core/string_util.h"
#include "engine/math/quat.h"
#include "engine/scripting/services/asset_services.h"

namespace engine::scripting {

namespace {

int lua_engine_save_prefab(lua_State *state) noexcept {
  if (!runtime_bound() || !lua_isinteger(state, 1) ||
      !lua_isstring(state, 2)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const char *path = lua_tostring(state, 2);
  if ((path == nullptr) || !script_path_in_jail(path, "save_prefab")) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const bool ok =
      (runtime_binding().services != nullptr) && (runtime_binding().assetServices->save_prefab != nullptr)
          ? runtime_binding().assetServices->save_prefab(runtime_binding().world, entity, path)
          : false;
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

int lua_engine_instantiate(lua_State *state) noexcept {
  if (!runtime_bound() || !lua_isstring(state, 1)) {
    lua_pushnil(state);
    return 1;
  }
  const char *path = lua_tostring(state, 1);
  if ((path == nullptr) || !script_path_in_jail(path, "instantiate") ||
      (reload_staging(ReloadEffect::CreateEntity) == ReloadStaging::Refused)) {
    lua_pushnil(state);
    return 1;
  }
  const runtime::Entity entity =
      ((runtime_binding().services != nullptr) &&
       (runtime_binding().assetServices->instantiate_prefab != nullptr))
          ? runtime_binding().assetServices->instantiate_prefab(
                runtime_binding().world, path)
          : runtime::kInvalidEntity;
  if (entity == runtime::kInvalidEntity) {
    lua_pushnil(state);
    return 1;
  }
  reload_note_created_entity(entity);
  push_entity_handle(state, entity);
  return 1;
}

// --- Async asset streaming (P1-M4-C2c) ---

// engine.load_asset_async(path [, priority]) → handle_index or nil
// priority: 0=Low, 1=Normal, 2=High, 3=Immediate (default=Normal)
int lua_engine_load_asset_async(lua_State *state) noexcept {
  if ((runtime_binding().services == nullptr) || (runtime_binding().assetServices->load_asset_async == nullptr)) {
    lua_pushnil(state);
    return 1;
  }
  if (!lua_isstring(state, 1)) {
    luaL_traceback(state, state, "load_asset_async: path must be a string", 1);
    core::log_message(core::LogLevel::Error, "scripting",
                      lua_tostring(state, -1));
    lua_pop(state, 1);
    lua_pushnil(state);
    return 1;
  }
  const char *path = lua_tostring(state, 1);
  if ((path == nullptr) || !script_path_in_jail(path, "load_asset_async")) {
    lua_pushnil(state);
    return 1;
  }
  std::uint8_t priority = 1U;
  if (lua_isinteger(state, 2)) {
    const lua_Integer p = lua_tointeger(state, 2);
    if ((p >= 0) && (p <= 3)) {
      priority = static_cast<std::uint8_t>(p);
    }
  }
  const std::uint32_t handle = runtime_binding().assetServices->load_asset_async(path, priority);
  if (handle == 0xFFFFFFFFU) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushinteger(state, static_cast<lua_Integer>(handle));
  return 1;
}

// engine.is_asset_ready(handle_index) → boolean
int lua_engine_is_asset_ready(lua_State *state) noexcept {
  if ((runtime_binding().services == nullptr) || (runtime_binding().assetServices->is_asset_ready == nullptr)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  if (!lua_isinteger(state, 1)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const std::uint32_t handleIndex =
      static_cast<std::uint32_t>(lua_tointeger(state, 1));
  lua_pushboolean(state, runtime_binding().assetServices->is_asset_ready(handleIndex) ? 1 : 0);
  return 1;
}

int lua_engine_add_script_component(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }

  const char *path = lua_tostring(state, 2);
  if ((path == nullptr) || (path[0] == '\0')) {
    lua_pushboolean(state, 0);
    return 1;
  }

  char scriptPath[math::ScriptBehaviour::kMaxPathLength + 1U] = {};
  if (!copy_path_strict(scriptPath, sizeof(scriptPath), path,
                        "add_script_component") ||
      !script_path_in_jail(scriptPath, "add_script_component")) {
    lua_pushboolean(state, 0);
    return 1;
  }

  lua_pushboolean(state,
                  apply_or_queue_script_component(entity, scriptPath) ? 1 : 0);
  return 1;
}

int lua_engine_remove_script_component(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }

  const bool removed =
      apply_or_queue_remove_component<runtime::ScriptComponent>(entity);
  lua_pushboolean(state, removed ? 1 : 0);
  return 1;
}

} // namespace

/// Registers this module's engine-table bindings; expects the table at the
/// top of the Lua stack.
namespace {

/// The engine-table functions this module registers.
constexpr ScriptFunction kAssetFunctions[] = {
    {"save_prefab", &lua_engine_save_prefab,
     "fun(entity: Entity, path: string): boolean"},
    {"instantiate", &lua_engine_instantiate, "fun(path: string): Entity?"},
    {"load_asset_async", &lua_engine_load_asset_async,
     "fun(path: string, priority?: integer): integer?"},
    {"is_asset_ready", &lua_engine_is_asset_ready,
     "fun(handle: integer): boolean"},
    {"add_script_component", &lua_engine_add_script_component,
     "fun(entity: Entity, path: string): boolean"},
    {"remove_script_component", &lua_engine_remove_script_component,
     "fun(entity: Entity): boolean"},
};

} // namespace

void register_asset_bindings(lua_State *state) noexcept {
  register_script_functions(state, kAssetFunctions);
}

} // namespace engine::scripting

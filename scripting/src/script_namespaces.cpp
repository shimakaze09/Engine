// Implements the script namespaces declared in script_namespaces.h. The
// shared API is made read-only with the Lua VM's read-only tables (the
// engine's patch, cmake/patch_lua.cmake), which read at full speed and
// refuse every write; a namespace is a plain table holding the API's
// names itself, so a global read is one lookup and the script may give
// its own namespace a metatable, as a strict-mode script does.

#include "script_namespaces.h"

#include <cstring>

extern "C" {
#include "lauxlib.h"
}

namespace engine::scripting {

namespace {

constexpr const char *kHostByPathKey = "engine.host_namespaces";
constexpr const char *kHostOrderKey = "engine.host_order";
constexpr const char *kConsoleKey = "engine.console_namespace";

/// Pushes the registry table under `key`, making it the first time.
void push_registry_table(lua_State *state, const char *key) noexcept {
  if (lua_getfield(state, LUA_REGISTRYINDEX, key) == LUA_TTABLE) {
    return;
  }
  lua_pop(state, 1);
  lua_newtable(state);
  lua_pushvalue(state, -1);
  lua_setfield(state, LUA_REGISTRYINDEX, key);
}

/// Marks the table at `index` read-only, then every table it holds and
/// its metatable, so no part of the shared API can be written. A table
/// already read-only is passed over, which also ends a cycle; `globals`
/// is never marked, since the engine still sets globals after scripts
/// start and no script can reach it.
void freeze_table(lua_State *state, int index, int globals) noexcept {
  index = lua_absindex(state, index);
  if ((lua_isreadonly(state, index) != 0) ||
      (lua_rawequal(state, index, globals) != 0)) {
    return;
  }
  lua_setreadonly(state, index);
  luaL_checkstack(state, 4, "freezing the shared API");
  lua_pushnil(state);
  while (lua_next(state, index) != 0) {
    if (lua_istable(state, -1)) {
      freeze_table(state, -1, globals);
    }
    lua_pop(state, 1);
  }
  if (lua_getmetatable(state, index) != 0) {
    freeze_table(state, -1, globals);
    lua_pop(state, 1);
  }
}

/// Freezes the metatable of strings and of every type luaL_newmetatable
/// made (each carries __name), so no script changes how a string or an
/// engine value behaves for another.
void freeze_type_metatables(lua_State *state, int globals) noexcept {
  lua_pushliteral(state, "");
  if (lua_getmetatable(state, -1) != 0) {
    freeze_table(state, -1, globals);
    lua_pop(state, 1);
  }
  lua_pop(state, 1);
  lua_pushnil(state);
  while (lua_next(state, LUA_REGISTRYINDEX) != 0) {
    if ((lua_type(state, -2) == LUA_TSTRING) && lua_istable(state, -1)) {
      if (lua_getfield(state, -1, "__name") == LUA_TSTRING) {
        freeze_table(state, -2, globals);
      }
      lua_pop(state, 1);
    }
    lua_pop(state, 1);
  }
}

bool is_option(const char *option, const char *name) noexcept {
  return (option != nullptr) && (std::strcmp(option, name) == 0);
}

/// collectgarbage for scripts: the options that read or run the collector
/// (count, collect, step, isrunning), not the ones that stop it or retune
/// it for the whole VM. Upvalue 1 is the base library's.
int script_collectgarbage(lua_State *state) noexcept {
  const char *option = luaL_optstring(state, 1, "collect");
  if (!is_option(option, "count") && !is_option(option, "collect") &&
      !is_option(option, "step") && !is_option(option, "isrunning")) {
    return luaL_error(state,
                      "collectgarbage('%s') would change the engine's "
                      "collector; scripts may use count, collect, step and "
                      "isrunning",
                      option);
  }
  lua_pushvalue(state, lua_upvalueindex(1));
  lua_insert(state, 1);
  lua_call(state, lua_gettop(state) - 1, LUA_MULTRET);
  return lua_gettop(state);
}

/// Moves `path` to the end of the host load order, the most recent.
void mark_most_recent(lua_State *state, const char *path) noexcept {
  push_registry_table(state, kHostOrderKey);
  const int order = lua_absindex(state, -1);
  const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(state, order));
  lua_Integer write = 1;
  for (lua_Integer read = 1; read <= count; ++read) {
    lua_rawgeti(state, order, read);
    const char *entry = lua_tostring(state, -1);
    if ((entry != nullptr) && (std::strcmp(entry, path) == 0)) {
      lua_pop(state, 1);
      continue;
    }
    lua_rawseti(state, order, write);
    ++write;
  }
  for (lua_Integer slot = write; slot <= count; ++slot) {
    lua_pushnil(state);
    lua_rawseti(state, order, slot);
  }
  lua_pushstring(state, path);
  lua_rawseti(state, order, write);
  lua_pop(state, 1);
}

} // namespace

void seal_shared_api(lua_State *state) noexcept {
  lua_pushglobaltable(state);
  const int globals = lua_absindex(state, -1);
  lua_getfield(state, globals, "collectgarbage");
  lua_pushcclosure(state, &script_collectgarbage, 1);
  lua_setfield(state, globals, "collectgarbage");
  lua_pushnil(state);
  while (lua_next(state, globals) != 0) {
    if (lua_istable(state, -1)) {
      freeze_table(state, -1, globals);
    }
    lua_pop(state, 1);
  }
  freeze_type_metatables(state, globals);
  // The one table every script reads and writes, as Roblox's `shared`:
  // state scripts mean to share goes here, and nothing else is shared.
  lua_newtable(state);
  lua_setfield(state, globals, "shared");
  lua_pop(state, 1);
}

void push_script_namespace(lua_State *state) noexcept {
  // The shared API is copied in, so a script finds `engine` or `math` in
  // one lookup, as fast as a global ever was, and the global table itself
  // is never reachable from a script.
  lua_pushglobaltable(state);
  lua_newtable(state);
  const int space = lua_absindex(state, -1);
  lua_pushnil(state);
  while (lua_next(state, space - 1) != 0) {
    lua_pushvalue(state, -2);
    lua_insert(state, -2);
    lua_rawset(state, space);
  }
  lua_pushvalue(state, space);
  lua_setfield(state, space, "_G");
  lua_remove(state, space - 1);
}

void push_host_namespace(lua_State *state, const char *path) noexcept {
  push_registry_table(state, kHostByPathKey);
  if (lua_getfield(state, -1, path) != LUA_TTABLE) {
    lua_pop(state, 1);
    push_script_namespace(state);
    lua_pushvalue(state, -1);
    lua_setfield(state, -3, path);
  }
  lua_remove(state, -2);
  mark_most_recent(state, path);
}

void push_host_global(lua_State *state, const char *name) noexcept {
  push_registry_table(state, kHostOrderKey);
  push_registry_table(state, kHostByPathKey);
  const int byPath = lua_absindex(state, -1);
  const int order = byPath - 1;
  for (lua_Integer slot = static_cast<lua_Integer>(lua_rawlen(state, order));
       slot >= 1; --slot) {
    lua_rawgeti(state, order, slot);
    lua_rawget(state, byPath);
    if (lua_istable(state, -1)) {
      // Raw: finding a name never runs a metamethod a script gave its own
      // namespace.
      lua_pushstring(state, name);
      lua_rawget(state, -2);
      if (!lua_isnil(state, -1)) {
        lua_replace(state, order);
        lua_settop(state, order);
        return;
      }
      lua_pop(state, 1);
    }
    lua_pop(state, 1);
  }
  lua_pop(state, 2);
  // Then the shared table, where any script may publish a function on
  // purpose, then the shared API.
  const int top = lua_gettop(state);
  if ((lua_getglobal(state, "shared") == LUA_TTABLE) &&
      (lua_getfield(state, -1, name) != LUA_TNIL)) {
    lua_remove(state, -2);
    return;
  }
  lua_settop(state, top);
  lua_getglobal(state, name);
}

void push_console_namespace(lua_State *state) noexcept {
  if (lua_getfield(state, LUA_REGISTRYINDEX, kConsoleKey) == LUA_TTABLE) {
    return;
  }
  lua_pop(state, 1);
  push_script_namespace(state);
  lua_pushvalue(state, -1);
  lua_setfield(state, LUA_REGISTRYINDEX, kConsoleKey);
}

void replace_engine_with_writable_copy(lua_State *state) noexcept {
  lua_getglobal(state, "engine");
  const int original = lua_absindex(state, -1);
  lua_newtable(state);
  lua_pushnil(state);
  while (lua_next(state, original) != 0) {
    lua_pushvalue(state, -2);
    lua_insert(state, -2);
    lua_rawset(state, -4);
  }
  lua_setglobal(state, "engine");
  lua_pop(state, 1);
}

bool push_running_namespace(lua_State *state, int level) noexcept {
  lua_Debug frame{};
  if ((lua_getstack(state, level, &frame) == 0) ||
      (lua_getinfo(state, "f", &frame) == 0)) {
    return false;
  }
  const int function = lua_absindex(state, -1);
  for (int upvalue = 1;; ++upvalue) {
    const char *name = lua_getupvalue(state, function, upvalue);
    if (name == nullptr) {
      break;
    }
    if ((std::strcmp(name, "_ENV") == 0) && lua_istable(state, -1)) {
      lua_remove(state, function);
      return true;
    }
    lua_pop(state, 1);
  }
  lua_pop(state, 1);
  return false;
}

bool set_function_namespace(lua_State *state, int functionIndex) noexcept {
  functionIndex = lua_absindex(state, functionIndex);
  const char *name = lua_getupvalue(state, functionIndex, 1);
  if (name == nullptr) {
    lua_pop(state, 1);
    return false;
  }
  const bool isEnv = std::strcmp(name, "_ENV") == 0;
  lua_pop(state, 1);
  if (!isEnv || (lua_setupvalue(state, functionIndex, 1) == nullptr)) {
    lua_pop(state, 1);
    return false;
  }
  return true;
}

void push_function_namespace(lua_State *state, int functionIndex) noexcept {
  functionIndex = lua_absindex(state, functionIndex);
  for (int upvalue = 1;; ++upvalue) {
    const char *name = lua_getupvalue(state, functionIndex, upvalue);
    if (name == nullptr) {
      break;
    }
    if ((std::strcmp(name, "_ENV") == 0) && lua_istable(state, -1)) {
      return;
    }
    lua_pop(state, 1);
  }
  lua_pushglobaltable(state);
}

} // namespace engine::scripting

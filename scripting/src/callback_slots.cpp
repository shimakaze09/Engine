// Implements the table of registered Lua event callbacks: ids, refusals and
// the release of registry references.

#include "callback_slots.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

#include <cstdio>

#include "engine/core/logging.h"

namespace engine::scripting {

int LuaCallbackSlots::add(lua_State *state) noexcept {
  if (!lua_isfunction(state, 1)) {
    lua_pushnil(state);
    lua_pushfstring(state, "%s expects a function", m_apiName);
    return 2;
  }

  for (std::size_t i = 0U; i < m_refs.size(); ++i) {
    if (m_refs[i] == LUA_NOREF) {
      lua_pushvalue(state, 1);
      m_refs[i] = luaL_ref(state, LUA_REGISTRYINDEX);
      m_fullReported = false;
      lua_pushinteger(state, static_cast<lua_Integer>(i));
      return 1;
    }
  }

  char message[96] = {};
  std::snprintf(message, sizeof(message),
                "%s handler table full (%zu registered)", m_kind,
                m_refs.size());
  if (!m_fullReported) {
    m_fullReported = true;
    core::log_message(core::LogLevel::Warning, "scripting", message);
  }
  lua_pushnil(state);
  lua_pushstring(state, message);
  return 2;
}

void LuaCallbackSlots::remove(lua_State *state) noexcept {
  int isInteger = 0;
  const lua_Integer id = lua_tointegerx(state, 1, &isInteger);
  if ((isInteger == 0) || (id < 0) ||
      (id >= static_cast<lua_Integer>(m_refs.size()))) {
    return;
  }
  int &ref = m_refs[static_cast<std::size_t>(id)];
  if (ref != LUA_NOREF) {
    luaL_unref(state, LUA_REGISTRYINDEX, ref);
    ref = LUA_NOREF;
  }
}

void LuaCallbackSlots::clear(lua_State *state) noexcept {
  m_fullReported = false;
  if (state == nullptr) {
    return;
  }
  for (int &ref : m_refs) {
    if (ref != LUA_NOREF) {
      luaL_unref(state, LUA_REGISTRYINDEX, ref);
      ref = LUA_NOREF;
    }
  }
}

} // namespace engine::scripting

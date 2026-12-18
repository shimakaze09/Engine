// Implements the engine-table function rows declared in script_function.h:
// registration, and the signature table it keeps in the VM's registry.

#include "script_function.h"

extern "C" {
#include "lauxlib.h"
}

namespace engine::scripting {

namespace {

/// The registry field holding the signature table: name to signature.
constexpr const char *kSignatures = "engine.script_function_signatures";

} // namespace

void register_script_functions(
    lua_State *state, std::span<const ScriptFunction> functions) noexcept {
  luaL_getsubtable(state, LUA_REGISTRYINDEX, kSignatures);
  for (const ScriptFunction &row : functions) {
    lua_pushcfunction(state, row.function);
    lua_setfield(state, -3, row.name);
    if (row.signature != nullptr) {
      lua_pushstring(state, row.signature);
      lua_setfield(state, -2, row.name);
    }
  }
  lua_pop(state, 1);
}

void push_script_function_signature(lua_State *state,
                                    const char *name) noexcept {
  lua_getfield(state, LUA_REGISTRYINDEX, kSignatures);
  if (lua_istable(state, -1)) {
    lua_getfield(state, -1, name);
    lua_remove(state, -2);
  }
}

} // namespace engine::scripting

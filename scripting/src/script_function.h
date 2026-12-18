// Declares the row every function a script reaches on the engine table is
// registered from: its Lua name, its C implementation, and its signature
// in the Lua Language Server's annotation notation. Registration records
// each signature in the VM's registry beside the function, so the
// definitions an editor reads (lua_definitions.h) come from what the VM
// actually holds and a function cannot be registered without its
// signature travelling with it.

#pragma once

#include <span>

extern "C" {
#include "lua.h"
}

namespace engine::scripting {

/// One engine-table function. `signature` is a LuaLS function type, such
/// as "fun(entity: Entity, x: number): boolean"; null declares none yet,
/// which the definitions give as fun(...): any. Static storage.
struct ScriptFunction final {
  const char *name = nullptr;
  lua_CFunction function = nullptr;
  const char *signature = nullptr;
};

/// Sets each of `functions` on the table at the top of the stack, and
/// records each one's signature in the VM's registry under its name for
/// script_function_signature. Leaves the stack as it found it. Cannot
/// fail short of Lua running out of memory, which raises as any Lua
/// allocation does.
void register_script_functions(
    lua_State *state, std::span<const ScriptFunction> functions) noexcept;

/// Pushes the signature registered for engine-table function `name`, or
/// nil when it has none or no such function was registered. Pushes one
/// value.
void push_script_function_signature(lua_State *state,
                                    const char *name) noexcept;

} // namespace engine::scripting

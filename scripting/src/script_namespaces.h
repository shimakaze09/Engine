// Declares the script namespaces (decision 0029): every script file runs
// in a namespace of its own, so a global it defines is its own, while the
// engine's API -- the engine table, the service namespaces, Components,
// the vector types and Lua's libraries -- is shared and read-only, so no
// script can change it for another. Scripts share data only on purpose:
// through the one `shared` table, a module table engine.require returns,
// or an entity's components.

#pragma once

extern "C" {
#include "lua.h"
}

namespace engine::scripting {

/// Makes the shared API read-only with the VM's read-only tables: every
/// table the global table holds, the tables they hold, their metatables,
/// and the metatables of strings and of the engine's value types. Reads
/// stay as fast as before; any write -- an assignment, rawset,
/// table.insert, setmetatable -- raises "attempt to modify a read-only
/// table". Limits collectgarbage to the options that do not retune the
/// VM's collector, then adds `shared`, the one writable table every
/// script sees. Call once, after every binding is registered, inside a
/// protected call (it allocates).
void seal_shared_api(lua_State *state) noexcept;

/// Pushes a new namespace: a plain table holding the shared API's names,
/// so a global read is one lookup, and whose `_G` names itself. Made
/// after seal_shared_api, it holds every global the engine sets. Inside a
/// protected call (it allocates).
void push_script_namespace(lua_State *state) noexcept;

/// Pushes the namespace of the host script at `path` (a script run
/// through load_script), made the first time and the same one after, so a
/// script reloaded or loaded again keeps its definitions. Marks it the
/// most recently loaded host script. Inside a protected call.
void push_host_namespace(lua_State *state, const char *path) noexcept;

/// Pushes what the host scripts define under `name`, looking from the
/// most recently loaded back, then in the `shared` table, where any
/// script may publish a function on purpose, then in the shared API; nil
/// when none does. How the engine finds a host script's function by name, as
/// call_script_function and the on_collision and on_anim_event fallbacks
/// do. Inside a protected call.
void push_host_global(lua_State *state, const char *name) noexcept;

/// Pushes the namespace the console and debugger evaluations run in when
/// no script is paused: one for the whole VM, so one evaluation's
/// definitions are there for the next. Inside a protected call.
void push_console_namespace(lua_State *state) noexcept;

/// Pushes the namespace the function running at `level` of `state`'s
/// call stack runs in, and returns true; false, with nothing pushed, when
/// there is no such function or it reads no globals.
bool push_running_namespace(lua_State *state, int level) noexcept;

/// Sets the global `engine` to a writable copy of the read-only one, for
/// allow_engine_stubs_for_tests. Inside a protected call.
void replace_engine_with_writable_copy(lua_State *state) noexcept;

/// Makes the namespace on top of the stack the one the Lua function at
/// `functionIndex` reads and writes its globals in, and pops it. False,
/// the namespace still popped, when the function has no global
/// environment to replace. Never raises.
bool set_function_namespace(lua_State *state, int functionIndex) noexcept;

/// The namespace a Lua function runs in, pushed; the global table when it
/// reads no globals. Never raises.
void push_function_namespace(lua_State *state, int functionIndex) noexcept;

} // namespace engine::scripting

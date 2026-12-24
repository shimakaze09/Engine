# 0029 — Every script has its own namespace; the engine's API is read-only

**Date:** 2026-12-12. Decided by the owner: scripts get separate
namespaces and full isolation, and they are powerful but cannot control
or write into the engine itself, at no cost in speed.

**Status:** In force (#1394). The contract is
`engine_integration_lua_script_namespaces`; the Lua patch and the reason
for each replacement are in `cmake/patch_lua.cmake`.

## Context

Every script shared one global table. A global one script assigned was
every script's, so two scripts that each defined `owner` or `update`
overwrote each other. The engine's API sat in the same table and was
writable: one line such as `engine.spawn_shape = nil` or
`Physics.raycast = my_fn` changed the engine for every script in the
run.

Other engines keep the two apart:
- Unity's C# scripts are classes, and the engine's API is compiled code
  no script can replace;
- Roblox gives each script its own environment, and Luau's
  `table.freeze` makes its libraries read-only, with reads as fast as
  before;
- Godot's scripts are classes, each with its own members.

There were three ways to do it in Lua 5.4:

1. **Proxy tables**, an empty table whose `__index` reads the real one
   and whose `__newindex` refuses. Measured over 20 million calls, a
   call through `engine.*` cost 25% more, and 44% more with a namespace
   that falls back through `__index` too.
2. **A per-script environment that falls back to the globals.** Every
   API read misses once before it hits, and the API tables stay writable.
3. **A read-only bit on tables in the VM**, as Luau's `table.freeze`.
   Reads are unchanged: the same 20 million calls took 0.80 s against
   0.81 s unprotected. Lua 5.4 has no such bit, so the engine patches
   the fetched Lua source as it patches bgfx
   ([0022](0022-the-engine-patches-bgfx-locally.md)).

## Decision

1. **The VM has read-only tables.** `cmake/patch_lua.cmake` adds a bit to
   a table's flags. Every store refuses a read-only table with "attempt
   to modify a read-only table": assignment, `rawset`, `table.insert`
   and `setmetatable`. `lua_setreadonly` and `lua_isreadonly` set and
   read the bit. A tree holding neither the original nor the patched
   text stops the configure, so a Lua update cannot drop the patch.
2. **The engine's API is read-only.** After every binding is
   registered, the `engine` table, the service namespaces, `Components`,
   the standard libraries, the tables they hold, their metatables and
   the metatables of strings and of the value types are made read-only.
3. **Every script file runs in a namespace of its own:** a plain table
   holding the API's names, with no metatable, so a global read is one
   lookup. `_G` names the namespace. A host script keeps one namespace
   per path across reloads, and each entity script module and
   `engine.require`d module gets its own. `load` without an environment
   runs in the caller's namespace, and a debugger evaluation runs in
   the paused frame's. Rebinding an API name, such as `engine = nil`,
   changes only that namespace.
4. **Scripts share data on purpose**, through the one writable `shared`
   table, a module table `engine.require` returns, or an entity's
   components.
5. **The engine finds a host script's function by name** in the newest
   host namespace that defines it, then in `shared`.
6. **`collectgarbage` only observes or runs the collector:** `count`,
   `collect`, `step` and `isrunning`. The collector is the VM's, so no
   script may stop or retune it for the others.

## Consequences

- A global one script used from another moves to `shared`. The samples
  had none; the tests that did were migrated.
- No script can stub an engine function. A test that loads a sample
  module against stubs calls `allow_engine_stubs_for_tests()`, which
  gives the scripts loaded after it a writable copy of `engine`; it is a
  test hook, which a build without the tests does not contain.
- A Lua update re-applies the patch, or the configure stops.

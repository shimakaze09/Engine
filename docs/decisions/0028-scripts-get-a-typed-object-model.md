# 0028 — Scripts get a typed object model on Lua; heavy gameplay runs as native C++ modules

**Date:** 2026-12-09. Decided by the owner, in two choices:
- the language: a typed object model on Lua, over a switch to Luau or
  hosting .NET for C# scripts;
- the speed: Lua plus native C++ game modules, over C# compiled ahead
  of time or LuaJIT. The goal is gameplay code that runs as fast as
  compiled C++, enough to drive an open world the size of GTA's.

**Status:** In force. The work is tracked in #1315 (Lua) and #888
(native modules). Built so far:
- component views generated from the reflection, read and written
  through the one registry-indexed seam (`engine.get_component`,
  `engine_integration_lua_component_views`);
- service namespaces (`Physics`, `Audio`, `Scene`, `Input`, `Time`,
  `Random`, `Debug`, `Navigation`, `Assets`), each member the `engine.*`
  function a row of one table names
  (`engine_integration_lua_service_namespaces`).

The rest is not.

## Context

Unity's C# scripting is productive for reasons beyond the runtime:
- a typed, namespaced API (`transform.position`, `Physics.Raycast`);
- scripts that are components with typed, serialized fields the
  Inspector edits;
- an IDE that completes names and reports type errors before play.

Scripting here has clean dependencies: `scripting/` uses only `core` and
`math`, and it reaches the World through a function table that `runtime`
fills in. Its shape is the problem:
- scripts see about 224 functions in one flat `engine.*` table,
  hand-written across about 30 binding files;
- a `LUA_BIND` generator exists beside them, so there are two binding
  mechanisms;
- the seam is one 125-function interface;
- some bindings call core input, console and `vfs` directly.

Hosting .NET would bring C# itself, at a cost this engine's six
platforms make high:
- it is a very large new dependency;
- the web and iOS builds need ahead-of-time compilation, which is why
  Unity built IL2CPP;
- Godot 4 still cannot export C# projects to the web.

Luau, Roblox's typed Lua dialect, would bring gradual types and a faster
interpreter, as a new dependency that every existing script would
migrate to.

No Lua runs as fast as compiled C++ on all six platforms:
- Lua 5.4 is an interpreter, often 10 to 50 times slower than C++ on
  heavy loops;
- LuaJIT approaches C on numeric code, but it speaks Lua 5.1, and its
  compiler cannot run where generating code at runtime is forbidden:
  iOS, the web and consoles.

Large open worlds are not built on fast scripts either. GTA V runs its
missions and gameplay logic as compiled bytecode in a script VM, and its
streaming, traffic, crowds and physics as native code. Unreal pairs
Blueprints with C++ modules it reloads in place (Live Coding), and Unity
pairs C# with Burst-compiled jobs.

## Decision

1. **Lua 5.4 stays the language.** No .NET and no Luau.
2. **One schema generates the API.** Components and services are
   described once, in the engine's reflection. The Lua API is generated
   from that description:
   - components as typed userdata with fields;
   - services as namespaced tables (`Physics`, `Audio`, `Scene`).
   Hand-written bindings remain only for behavior the schema cannot
   describe, on the same generator.
3. **Scripts are components with typed fields.** A script's properties
   declare their types, references included. The Inspector edits them,
   and a load refuses a value of the wrong type.
4. **Types reach the author's editor.** The generator also writes Lua
   Language Server definitions, so editors complete names and report
   type errors as an IDE does for C#.
5. **One seam per domain.** Bindings reach engine systems only through
   scripting's per-domain service tables, plus leaf utilities. A gate
   enforces it.
6. **`engine.*` stays** as a layer over the new API until a migration is
   approved, so existing scripts keep running.
7. **Heavy gameplay runs as native C++ modules.** Lua carries logic,
   rules and authoring. Anything heavy is written in C++ game modules,
   at C++ speed, because it is C++:
   - **Systems over many entities.** A module's systems are queries
     over components, run on the job system in a fixed order (#1322).
   - **Hot reload in the editor.** The editor loads modules as libraries
     and reloads them in place (#1323).
   - **Static linking for shipping.** A shipped game compiles them in,
     which the web and iOS require (#1324).
   - **One schema for both tiers.** Modules see the engine, and register
     their own components, through the same schema as Lua (#1325).
   A profile with a budget decides what moves from Lua into a module.

## Consequences

- A component added to the World reaches Lua, the Inspector and the
  type definitions without hand-written binding code.
- The seam split comes first (#1316, #1317), since the generator binds
  through it (#1318).
- Agents gain from the same schema: the command and tool descriptions of
  0027 and the script API describe the engine in one way.
- Native game modules leave the vision's parking lot, where "a plugin
  system" sat. #888 tracks them in Backlog, since no slice needs them
  yet. Open-world scale is the goal they serve.

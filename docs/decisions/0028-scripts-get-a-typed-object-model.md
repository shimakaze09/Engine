# 0028 — Scripts get a typed object model; Lua stays the language

**Date:** 2026-12-09. Decided by the owner, choosing among a typed object
model on Lua, a switch to Luau, and hosting .NET for C# scripts.

**Status:** In force. The work is tracked in #1315; none of it is built
yet.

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
7. **Heavy per-frame work is native.** Gameplay logic is written in Lua.
   A profile with a budget decides when a system moves into a C++
   component.

## Consequences

- A component added to the World reaches Lua, the Inspector and the
  type definitions without hand-written binding code.
- The seam split comes first (#1316, #1317), since the generator binds
  through it (#1318).
- Agents gain from the same schema: the command and tool descriptions of
  0027 and the script API describe the engine in one way.

# 0026 — Components form a DAG, not only modules

**Date:** 2026-12-08. Decided by the owner: every module and every system
is decoupled, nothing low calls anything high, and no two systems call
each other in a loop; where they do, it is fixed.

**Status:** In force. `tools/check_component_cycles.py` runs in CI. The
ten cycles found when it was added (#1275 to #1284) were all broken by
2026-12-09, so its baseline, `tools/component_cycles_baseline.json`,
holds none and any cycle fails the gate.

## Context

`tools/check_module_deps.py` already keeps the thirteen modules acyclic
and downward. Inside a module nothing did. Measured when this was
decided: 382 components, 97 of them in 10 cycles. Some examples:
- `core`: `platform` includes `input` (to feed it events), `input`
  includes `input_map`, `input_map` includes `atomic_file`, and
  `atomic_file` includes `platform` again.
- `scripting`: `scripting.cpp` registers every binding file, and every
  binding file includes `scripting.h` back.
- `runtime`: `engine` and `editor_bridge` include each other.

A cycle means no member can be built, tested or understood without all
the others. It also means a change anywhere in the loop can break
anything else in it.

## Decision

The unit is the component, as in John Lakos's *Large-Scale C++ Software
Design*: the files of one module that share a stem (`world.h`,
`world.cpp`). Component A depends on B when any of A's files includes
B's header. The components of the whole engine form a directed acyclic
graph, so every component sits on a level above everything it uses.

- **Gate.** `tools/check_component_cycles.py` builds the graph from the
  includes and refuses any cycle its baseline does not hold, along with
  the includes that close it. A baseline group that grows or merges with
  another is refused too. A group that shrinks or goes must be recorded
  with `--update-baseline`, so the list only moves one way.
- **How cycles are broken.** These are the established techniques:
  - move what both sides share into a lower component (types, a small
    interface);
  - invert the call: the lower side declares a callback or an interface,
    and the higher side registers it, as the runtime's bridges already
    do between modules;
  - merge two components that are really one.

## Consequences

- No new cycle can land.
- Each baselined cycle is a tracked debt row. Foundation layers come
  first: core, then the subsystems, then runtime and editor.
- A dependency that a callback inverts is a runtime coupling the
  include graph cannot see. Review still judges those, as it judges the
  bridges.

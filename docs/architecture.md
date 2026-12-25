# Architecture

The invariants a change must preserve, and what each module is responsible
for. Current behavior lives in the code — this document states the rules
that behavior must satisfy, not what the code presently does. Where the two
disagree, that is a defect in one of them; report it.

## Module dependency graph

```
app → editor → runtime → renderer / physics / navigation / scripting / audio → content → core / math
      player → runtime
```

The player sits beside the editor, not above it: it reaches the runtime
and everything under it, and nothing in `editor/`.

The chain states direction, not adjacency: reaching further down
(`editor → renderer`) is legal. Within the bottom tier the direction is
`math → core`; `core → math` is forbidden. The mid-tier subsystem
modules are siblings and must not include or link each other — they meet
only in `runtime`, which owns the bridges. `navigation` sits lowest of
them, on `core` and `math` alone: the runtime hands it the level through a
sampler over the physics world, so it never sees physics. `content` is the generic asset
layer: it depends only on `core` and must never link a subsystem module.

`tools/check_module_deps.py` enforces this. It validates every first-party
`#include "engine/<module>/..."`, rejects includes of another module's
private headers in `src/` or `test_hooks/`, rejects foreign include
directories hand-wired via `*_INCLUDE_DIRS` (a dependency is expressed only
as a dep on the target, so CMake usage requirements stay the single source
of truth), and requires a module whose *public headers* include another's to
declare that module as a PUBLIC dep. It also holds SDL behind the platform
layer: an include of
`<SDL3/...>`, or of the ImGui SDL3 backend header that declares SDL types, is
legal only in the files the gate's `SANCTIONED_SDL_USERS` names: the
platform layer's own files in `core/src/`, and `editor/src/editor.cpp`,
which drives that backend. The platform layer is also where every program
the engine or its tools start is started, through one child-process runner
(`core/include/engine/core/process.h`: Win32 on Windows, SDL's process API
elsewhere, `engine_unit_process`); `tools/check_duplicate_primitives.py`
rejects a process launch anywhere else.

Inside a module the same holds one level down (decision 0026): its
components, the files sharing a stem, form a DAG, and
`tools/check_component_cycles.py` refuses any include that closes a
loop; its baseline, `tools/component_cycles_baseline.json`, holds none.

The gate carries an allowlist of exceptions, `KNOWN_VIOLATIONS`. **That
file is the authoritative list** — do not restate its entries here. An
entry that no longer matches anything is itself a finding, so each fix
deletes its own entries. The rule is [CI] for every edge not on the list
and [REVIEW] for the listed ones. One kind of entry is permanent rather
than pending: the editor includes the runtime's private component
registry, so the Inspector's dispatch is generated from the runtime's
component table instead of copied.

The visibility check runs one direction only: an under-declared dep is
[CI]; a PUBLIC dep no public header needs stays [REVIEW], because proving a
dep unnecessary means proving no consumer relies on the propagation, which
include edges cannot show.

## Subsystem ownership

Every mutable subsystem has exactly one owner, in four tiers:

- **Engine tier** — `engine::bootstrap` / `engine::shutdown` own core
  services (LIFO, with partial-init rollback), the cvar and console tables,
  the scripting VM, the audio device, DAP, the texture registry, renderer
  teardown, and the active `EngineConfig`. Caller-supplied configuration
  strings are copied into engine-owned storage, staged so a rejected path
  leaves the previously adopted configuration intact — the active
  configuration is read for the whole process lifetime and must not borrow
  an embedder's buffers.
- **Run tier** — `EnginePipeline::Impl` owns the World, the asset
  database/manager/streaming, the main and auxiliary command buffers and
  the frame context holding the per-thread render-prep buffers, the mesh
  registry, the
  service locator and registry, game-binding state, and published bridge
  services. Its `teardown` is the single audit point for run residue: a
  second pipeline run in one process starts clean.
- **World tier** — `World` owns ECS, hierarchy, persistent ids, the physics
  context, timers, cameras and the gameplay random stream. A parent's
  children are listed in ascending entity index, the scene file's order,
  which a save and a load keep and deleting an unrelated entity never
  changes (`engine_unit_runtime_world`).
- **Editor tier** — `EditorSession`, behind the bridge. A world rebind is a
  full session transition.

Compatibility globals are non-owning aliases, set and cleared by their
owner. **No global may lazily resurrect a subsystem**, and there is
deliberately no process-global service locator. Pure caches and immutable
config tables are exempt from de-globalization. The single-engine-process
assumption stands.

## Entities and the World

- Internal `Entity` is `{index, generation}`; index 0 is invalid. Any handle
  that can outlive, cross or be rebound between Worlds also carries and
  validates World identity. Generation reuse must not silently alias a
  stale handle within the supported lifetime; capacity and wrap behavior
  require explicit tests.
- Creating entities and adding or removing components is legal only in
  `WorldPhase::Input`, where `on_begin_play` also runs, so a begin-play
  callback may spawn. Immediate destruction is legal in `Input` and
  `EndPlay`; a destroy during `Simulation` is queued for the EndPlay
  flush. Writable transforms
  during Simulation require the `SimulationAccessToken`; every other
  component's mutable pointer is its owning system's write path in the
  phase that system runs and maintains no derived table, so a component
  with derived state (the name lookup) exposes no mutable pointer. Never
  break transform double-buffering or persistent-id behavior.
- User-facing objects are created through `create_scene_object` and always
  own a non-removable Transform; `create_entity` is the internal bare-ECS
  escape hatch. Spatial components and children consume the composed world
  matrix. The world position, rotation and scale beside it make it up again,
  below a mirrored parent too and except where a stretched one shears its
  child, so a camera and a spring arm, which go by the rotation, point the way
  a model in their place does, as do a light and a particle emitter, which go
  by the matrix (`engine_integration_mirrored_carrier`,
  `engine_unit_particle_emitters`).
- Dynamic rigid bodies must be hierarchy roots; descendant colliders form
  one compound body owned by their nearest rigid-body ancestor. Collision
  and queries consume the composed world pose.
- Render prep culls each draw by its mesh's object-space bounds (computed
  at upload; a skinned mesh's widened past its bind pose) under the draw's
  transform, and a foliage instance's widened by its wind sway; never by a
  collider. It culls the draw list against the main camera, and keeps a
  culled draw in a separate auxiliary list, tagged per pass, when sweeping
  it along the directional light reaches the view, a shadow-casting local
  light's range overlaps it, or a capture camera sees it; the shadow and
  capture passes consume both lists, the main passes only the first
  (#524).
- Destroying an entity destroys its whole transform subtree; deferred
  destruction queues the subtree so EndPlay fires for every member. The
  World keeps a child index (parent/child/sibling links per transform,
  rebuilt by propagation and maintained by add/remove/teardown), so
  subtree collection, cascade destroy and child enumeration cost the
  subtree, never the world (#517).

## Frame

Every fixed step runs whole before the next, on one explicit chain:

```
gameplay[n] → begin[n] → update[chunk] → physics[chunk] → resolve → commit[n] → end[n] → gameplay[n+1]
```

Gameplay (the step's `on_fixed_tick`, navigation agents, animation and
their deferred-mutation flushes) and the World's phase changes run on the
main thread; only the chunk work and the resolve are jobs, in a graph of
the step's own that is waited out before the step commits
(`runtime/src/simulation_step.h`). So the happens-before relation holds by
construction for zero jobs, disabled physics, submission failure,
catch-up steps and every worker count. Between steps, ending the step
recomposes transforms, then steps the particle emitters and evaluates
spring arms and cameras for the step just committed. After the last
commit, transform propagation and that step's emitters, spring arms and
cameras run on the main thread before any render-prep job; then
render-prep jobs fill per-thread command buffers that are merged for the
backend flush.

Work outside the job graph: asset streaming runs on its own four worker
threads behind a mutex, and uploads happen on the main thread; the render
device is main-thread only; hot reload of shaders, scripts, textures,
meshes and sounds polls only while an editor bridge is published. On the web every thread
comes from the page's prewarmed pthread pool, whose size and the job
system's share of it are one budget in the root `CMakeLists.txt`: a thread
past the pool would start only after the main thread yields, so a join on
it would hang the page. `on_tick`, timers and coroutines run once before
the frame's steps, and each step's gameplay inside it as above; collision
callbacks, EndPlay and the final flush run after render prep and before
submission.

Test the production pipeline, never a copied scheduler model.

### Determinism invariants

Two runs of the same inputs produce the same `World::state_hash()`
sequence, on any platform and at any worker count. That holds only
because each of these does:

- **One fixed step, one cadence.** Physics, transforms, animation,
  particles, spring arms and cameras evaluate per fixed step with the exact
  fixed delta. A frame runs each of its steps whole before the next: Lua's
  `on_fixed_tick`, the navigation agents and animation, then that step's
  own job graph of transform update, physics and collision resolve
  (`runtime/src/simulation_step.h`), so a step's scripts read what the
  step before simulated and their writes reach their own step's physics,
  as Unity's `FixedUpdate` and Godot's `_physics_process` do
  (`engine_integration_fixed_tick_physics_order`). Each step's input
  snapshot answers every input query in its `on_fixed_tick`, so a press is
  seen in exactly one step at any frame rate. Timers come due per fixed
  step and dispatch once per frame; `wait_frames` counts ticks. `on_tick`
  stays per frame and runs before the frame's steps, so what it moves is
  in the history the first step snapshots. A
  system that integrates once per rendered frame makes its own behaviour
  frame-rate dependent, and `elapsed` accumulated per frame does not even
  agree with itself across frame schedules.
- **Frame time is injectable.** `set_frame_delta_override` is the only
  seam; nothing else reads a wall clock to decide how much to simulate.
  Tests assert step counts, never durations
  (`tools/check_test_timing.py`). The `sim.time_scale` cvar (0 to 4)
  scales the time a frame feeds the accumulator, never the fixed step, so
  slow motion and fast forward change how many steps a frame takes and
  nothing about what a step computes; a paused Step is one step at any
  scale, and audio plays at real time.
- **Input is replayable per step.** Which step an event lands in follows
  its wall-clock timestamp, so the input a run's steps read is recorded,
  not rederived: the input log (`core/src/input_log.cpp`) keeps each
  step's snapshot, and the one the action mapper compares it with, keyed
  by the step's tick. A replay feeds those to the steps in place of the
  recorded events, so with the delta override a run reproduces at any
  frame schedule (`engine_integration_input_replay`). Only step
  snapshots are recorded; `on_tick` and touch read live devices during a
  replay. The pipeline ends a log with the play session, whose ticks
  restart at zero. A play recording
  (`runtime/include/engine/runtime/play_recording.h`) pairs the log with
  `World::state_hash` checkpoints the pipeline takes between frames, tick 0
  first, so a replay reports the first tick and hash section where it
  diverged rather than diverging silently, as Doom's demo consistency
  check does (`engine_integration_play_recording`).
- **Randomness is explicit state.** `core::Rng` over state the caller
  holds, seeded by a decision and never from a clock or the operating
  system. The World owns the gameplay stream; Lua's `math.random` routes
  to it and Lua's string-hash seed is pinned, so table iteration order
  over string keys is the same in every process.
- **Ordering is total wherever a thread can affect it.** Render prep
  produces per-thread buffers and merges them, so the draw sort's final
  comparison folds the owning entity and the model matrix bit for bit: a
  comparison that leaves two draws equivalent lets an unstable sort keep
  whichever order the threads produced. Anything else assembled from
  parallel work owes the same total order.
- **Hashes are FNV-1a over exact bits.** No `std::hash` (unspecified
  across implementations) and no unordered container in anything a hash
  or an iteration order is derived from. Persisted identity uses the
  FNV-1a helpers in `core/include/engine/core/hash.h`.
- **Floating point is pinned by the build.** `-ffp-contract=off`, no
  fast-math, standard excess precision. The deterministic scalar set
  replaces the C library's transcendentals wherever simulation state
  depends on them.

A change that touches any of these carries a determinism test, and the
`verify` skill names which.

Every scene-derived input to one submission — camera, prepared draws,
lights, capture requests — comes from a single World content epoch: a
pending scene op commits in its own stage after the render stage has
submitted the frame.

## Capacity

Fixed-capacity storage is the engine's memory model, so what happens *at*
capacity is part of the contract, not a per-call-site choice. One past
capacity must:

- **Refuse, and report.** Return an explicit failure the caller must
  handle. Never terminate the process, never silently drop the item, never
  truncate an identity, and never log a fallback that did not happen.
- **Be reachable in tests.** Zero, one, many, exactly at capacity, one
  past, and handle reuse across the generation wrap.

A capacity limit that can be met in normal use is a design defect, not a
robustness feature: raise it or make the storage grow at a cold boundary.

Fixed storage of a non-scalar type is value-initialized with parentheses,
`std::array<T, N> m = std::array<T, N>();`, never an empty braced list.
The two are the same initialization byte for byte, but MSVC lowers the
braced list element by element in its front end, and for a default
member initializer of a non-template class it does so in every
translation unit that includes the header, constructed or not: `world.h`
alone cost 16 s per includer that way. `tools/check_array_value_init.py`
rejects the braced form from 256 elements up and for template-sized
arrays, and `--fix` rewrites it.

## Serialization

One authoritative persistent-component registry generates or mechanically
validates parse, copy, reset, migration and codec coverage; a missing row
fails to compile rather than silently skipping a type. Reflected fields
serialize under a stable wire key, never the C++ member name, so a rename
declares the old key instead of migrating content.

A document names an asset by its persistent identity, never by a path or
by a path-derived id: `AssetGuid` is what a source `.meta` records and a
document stores, a cooked output is a sub-asset of it under a local id,
and the 64-bit asset id beside it is this session's handle for where the
bytes are. Every path that points a component at an asset writes the
identity with the id, so a save cannot carry one without the other, and
nothing invents an identity an asset does not have. A material names
its parent and textures the same way (material schema v4). Not yet true
of script and animation-controller paths (#627).

Scenes, prefabs and materials are written one field per line
(`core::JsonLayout::Lines`: an object member per line, a vector or colour
on its member's line, each entity on its own lines, keys in registry
order, floats in the fewest digits that read back as the same float), as
Unity's text scenes are, so a diff names the field that changed and two
authors' edits to different fields merge. In-memory snapshots stay compact.
Every committed document is in exactly the form the engine writes
(`engine_integration_canonical_documents`, whose `--rewrite` argument
brings a hand-edited or generated one into it).

An entity's persistent id is what a document's parent links name. The
editor draws the ids of entities it authors from a stream over the whole
32-bit range seeded with OS entropy (`PersistentIdSource::Scattered`), as
Unity's scene fileIDs are random, so two authors who each add an entity on
separate branches do not both take the next id, and an id a saved scene
once held does not come back after a reload. A play session, and every
runtime without an editor, draws sequentially, so what a session spawns
is deterministic; a scene load keeps the World's policy
(`engine_integration_persistent_id_policy`).

An authored document's schema version gate is exact: the one current
revision loads, an older or newer one is refused, and a document naming
no revision is refused with them (the input map still defaults a missing
version, #671). Cooked outputs are regenerable and their loaders still
accept older revisions; that policy is unwritten (#671). The project is unreleased, so a format change migrates the
tree once instead of adding a read path per past revision — a reader that
guessed would drop the fields it no longer knows and resave the document
as a reduction of itself. A format change carries the tree migration and
production-path tests for the new revision and for the refusal of the
old. Parse, load or restore failure leaves the destination unchanged; a
scene load stages into a replacement World and commits only on success. A
scene or prefab key that no reader looks up (a misspelt component, a
field from a newer build) still loads, and is named by path as an
`unknown_key` Warning in the load's report and the log, since the next
save drops it. The JSON parser records each member a reader finds, and
the loader walks the document for the rest; keys retired on purpose are
listed so that older files load silently
(`engine_unit_scene_validation_report`, `engine_unit_prefab`), and the mark
the asset packer signs a cooked prefab or material with is its own to read,
so no load names it (`engine_unit_gltf_material_cook`). Sidecars
and materials, which other builds also write, keep their unread
top-level members verbatim through a rewrite
(`engine_unit_asset_sidecar`, `engine_unit_material_writer`); the
per-machine stores (input bindings, editor state, recent lists) name
theirs in the log instead (`engine_unit_input_map`,
`engine_unit_editor_recent_list`). An enum value this build does not
know, such as a light type or camera projection from a newer build, is
refused by name at load and at the World's ingress, never mapped to a
default, and one predicate decides an orthographic projection for the
camera manager, the renderer and Lua (`engine_unit_scene_serializer`,
`engine_integration_camera`). A number no picture can be taken with, such
as a Camera's far plane before its near one, refuses no file: the World
keeps the nearest that works, as it does for a collider's friction, and a
Warning names the object, the value and both numbers
(`engine_unit_world_views`). One rule, `camera_lens.h`, says which numbers
those are for the World, the camera manager, the Inspector, which shows
what a typed one became, and Lua, which refuses it
(`engine_unit_camera_lens`, `engine_unit_editor_view_values`,
`engine_integration_camera_ingress_lua`).

The input log is the one binary document: a magic, an exact `u32`
version, the steps, and a footer carrying the step count and an FNV-1a
checksum, so a truncated or damaged log is refused as surely as an
unknown revision. A recording streams into a staged sibling temporary
through a fixed ring and commits on end; a replay validates the whole log
before it replaces anything. A play recording's `.demo` manifest is text
beside it: its revision, the log's seal (step count and checksum), and the
checkpoints, read strictly and written last through the staged atomic
write, so a log and a manifest not written together are refused, and a
recording never replaces an existing one.

See the `serialization` skill for the procedure.

## Renderer

- Command construction stays separate from backend execution. Code
  outside the bgfx backend (`renderer/src/render_device_bgfx*`) speaks
  only the engine-facing `RenderDevice` vocabulary — handles,
  descriptors, shader params, render state. bgfx concepts must not
  reappear above the backend. The one sanctioned exception is the
  editor's ImGui renderer, `editor/src/imgui_impl_bgfx.cpp`.
- Device resources are owned by whichever system created them; destruction
  is immediate and idempotent, and device shutdown invalidates every
  outstanding handle. Owners release before the device goes, and a registry
  closed with no live device reports every resource it could not release
  rather than dropping it silently.
- The device's lifetime is its own: a run may never flush, so shutdown
  releases a live device on its cold path as well as its warm one.
- Compute is part of the device contract, gated by `caps.compute`:
  compute programs, storage buffers (vec4 elements, written by the CPU or
  by dispatches, never both, as bgfx and the explicit APIs require),
  storage images and dispatch. Dispatches record into compute passes that
  run after everything recorded before them; a draw inside one is
  dropped, and binding a render target leaves it
  (`engine_integration_compute_dispatch_gpu`). With `caps.drawIndirect`
  a dispatch may also write indexed draws' arguments into an IndirectArgs
  storage buffer, which `draw_indexed_indirect` draws a run of; a draw a
  dispatch gave no instances draws nothing, which is how GPU culling drops
  one (`engine_integration_draw_indirect_gpu`). An Instances storage
  buffer holds a GPU-resident set of instances, the model's columns and
  parameters an instanced program reads, which a dispatch reads to write
  each instance a draw of its own, and `draw_instances_indirect` draws
  those with the set as their instance stream, each from the first
  instance its arguments name (`engine_integration_instances_indirect_gpu`).
  A GpuWords storage buffer holds 32-bit unsigned words a dispatch reads
  and writes with atomics, a counter and the list it appends, and a draw's
  stages read through `bind_storage_buffer` as a dispatch does: a dispatch
  can turn the counter into a draw's instance count and the draw fetch
  each instance through the list
  (`engine_integration_storage_words_gpu`). The engine's own culling
  (`instance_cull.h`, compute programs the shader system loads and
  reloads as it does a draw program) works that way: a dispatch keeps an
  instance while its bounds reach inside every plane of a view's frustum,
  the CPU's `frustum_excludes_box` test, and appends it to the view's
  list of the set's instances; a second turns the list into the view's
  one indexed draw and zeroes its counter; and the draw's vertex stage
  (`instance_list_fetch.sh`, the INSTANCE_LIST variants) fetches each
  instance through the list. 100,000 instances are culled and drawn with
  the same device calls as 1,000
  (`engine_integration_instance_cull_gpu`). Its first producer is the
  Mesh Scatter: the runtime's `SceneInstanceSets` writes each scatter's
  instances into an `InstanceSetList` only when their content hash
  changes, the renderer's "instance sets" row keeps three buffers per
  set under its key (the instances, a list per view that culls the set,
  and a draw per view), uploads on a changed hash and records each set's
  dispatches against the view's frustum before the G-buffer pass, which
  draws the camera's list indirectly; on the forward path the opaque pass
  draws it after its runs with the forward instance-list program, which
  reads the list on units 5 and 6 because its image-based light samples
  from 14 and 15 (`renderer/src/forward_instance_sets.h`). The row runs before the shadows
  row, whose shadow maps are views of the set too: the directional
  cascades record dispatches per set and cascade against the cascade's
  caster frustum before any tile, and each spot map and point face that
  redraws records its own before binding its tile; each draws its list
  with the family's instance-list depth program, and the set's key and
  content hash fold into the maps' cache keys. Render prep leaves the
  camera draws to the set and marks the scatter's remaining shadow
  casters `kPassSetInstance`, which the shadow maps skip while they draw
  the set. The reflection probe bakes in the Game view's flush before
  the rows run, so it uploads and culls the view's sets itself, once
  against the cube of its capture distance for its six faces
  (`record_instance_set_probe_view`), reached through a callback the
  flush hands the bake, and render prep gives the set's instances no
  probe bit. A scene capture, drawn
  later in the frame, records its own dispatches per set against its
  view before binding its target and draws its list with the forward
  instance-list program (`renderer/src/offscreen_instance_sets.h`), so render prep
  gives the set's instances no capture bits where the camera culls the
  set
  (`engine_integration_mesh_scatter_gpu`, which compares a set with its
  commands under a sun, a spot and a point light, every covered pixel
  exact and shadows within one filter tap). The camera's cull also drops
  what the view's depth hides, the hierarchical-Z test of Unreal's HZB,
  in Nanite's two phases (`r_instance_occlusion`). The first phase, the
  camera's cull, tests each box against the depth pyramid the view built
  last frame (`renderer/src/depth_pyramid.h`, a power-of-two mip chain of
  the farthest depth under each texel, with the view-projection and frame
  it was drawn with): `instance_occlusion.sh` projects the box through
  that view-projection and finds it hidden when its nearest corner lies
  behind four samples of the level where it covers two texels each way,
  and sets it aside in the occluded view's list. Once the first phase is
  drawn (into the G-buffer, or the forward path's scene target), the
  view's pyramid is rebuilt from that depth, and the second phase
  (`renderer/src/instance_set_reveal.h`, `instance_reveal.cs.sc`) tests
  what was set aside against it and draws what is no longer hidden into
  the same target, so nothing shows a frame late; the pyramid then serves
  the next frame's first phase. A box behind the camera or past the edge
  of the pyramid's view is kept, as is every box of a view with no
  pyramid from its frame before; shadow, capture and probe views cull by
  frustum only, since the camera's depth says nothing of what they see
  (`engine_integration_instance_occlusion_gpu`,
  `engine_integration_instance_occlusion_scene_gpu`).
  WebGL2 has no compute
  stage, so the shader cook builds no essl compute binary, nor an essl
  binary of a draw stage its manifest entry marks `"storage": true`, and
  a web device reports none; a feature that dispatches keeps a CPU path
  for it.
- Forward and deferred are peer paths
  ([0017](decisions/0017-materials-carry-a-shading-model.md)): a change to
  either preserves the other's behavior and transparency. Prefer CPU-verifiable tests; GPU tests carry the `gpu`
  label. **A green test suite is not evidence a renderer change works** —
  see the `verify` skill.
- **Shading is a material's property, never the build's.** A frame mixes
  shading models, so the model is a `Material` field and the draw sort
  key carries its shading-program id (7 bits, at most
  `kMaxShadingPrograms` = 128; the Pbr, Toon and Unlit presets are ids
  0–2). Every program table under that limit holds all 128: the shader
  system and the device are sized from one budget, the engine's own
  programs plus three per shading program (forward, instanced, skinned),
  and bgfx is built for two shaders per program
  (`renderer/src/program_capacity.h`; `engine_unit_shader_system`, and
  `engine_integration_shader_program_budget_gpu` counts a booted
  renderer's own programs against their budget). Opaque draws group into one contiguous run per program; the
  transparent half sorts back to front first, so a program recurs there
  wherever depth interleaves it (#669). A shading program's forward
  program is a surface fragment wrapped by the forward pass: the fragment
  (`surface_pbr.sh`, `surface_toon.sh`, `surface_unlit.sh`, to the
  contract in `engine_assets/shaders/bgfx/surface.sh`) says how the
  surface answers one light and what it shows where none reaches it, or
  that it is unlit, and `pbr.fs.sc` owns the light loops, the shadow
  multiply, the image-based ambient, the fog and the alpha modes; the
  presets' look is held by `engine_integration_shading_models_gpu`. An
  authored fragment is a `.surface` source asset: the packer compiles
  `pbr.fs.sc` around it (under `ENGINE_SHADING_AUTHORED`, the fragment on
  the include path as `authored_surface.sh`) in each variant a program's
  fragment is asked for, into `bgfx/cooked/` beside it, behind its cook stamp
  (`engine_integration_asset_packer_surface`). A material names one by
  the surface's identity under "program", written only when set,
  inherited through its parent chain and cleared by null in a child; the
  renderer gives a surface the next free program id past the presets the
  first time a material names it, loading the cooked fragment with the
  shared forward vertex stage, and the draw key carries that id. A program
  that does not load keeps its id, is logged naming the material and the
  surface, and its draws fall back to physically based until it does: the
  editor's hot reload poll asks again for every material's program, which
  loads one whose surface a cook has finished since its last try (the
  cook's index, written after every binary, has moved),
  and a loaded program follows its recook through the shader system's own
  reload, at its surface's new path when the editor moves or renames the
  surface (`engine_unit_surface_relocation`,
  `engine_integration_editor_surface_gpu`). A surface declares its
  parameters (surface.sh's `ENGINE_PARAM_*` lines), which the cook records
  in its index beside the binaries and the renderer registers for the
  surface's id with each cook it loads, so a material's values reach the
  surface as they would a preset's. The material editor picks a material's
  program among the catalogued surfaces (`engine_unit_material_program`,
  `engine_unit_editor_material_edit`, `engine_unit_surface_parameters`,
  `engine_integration_authored_surface_gpu`). A pass binds one program per run;
  scene captures and reflection-probe faces do too, so a capture shades a
  material as the main view does (`engine_unit_scene_capture_flush`).
  Adding a program means registering it and its run, never a global mode,
  a cvar or an engine code change
  ([0018](decisions/0018-authors-compose-shading.md)). A model's program is the shared forward source
  cooked with that model's define, which picks its surface fragment. A
  define names the stages it changes (`renderer/src/shader_defines.h`), and
  a stage is cooked in, and looked up by, only the defines that change it.
  A program with a stage whose variant is not cooked does not load, with an
  error naming the file; no other variant stands in for it, which would
  shade a model as another while the engine believed otherwise
  (`engine_unit_shader_load_report`). `tools/check_shader_variants.py`
  holds the presets to the manifest and an authored surface's program to
  the surface cook's list, and refuses a variant with a define that does
  not change its stage. `engine_unit_shader_requests` holds every pass to
  the manifest both ways: as a desktop device, as one with few samplers and
  as a web page, each stage asked for is cooked, and each stage cooked is
  linked by one of them.
  The G-buffer carries no shading-model channel, so a model
  the deferred path cannot express draws forward over the deferred
  depth, and instanced batching belongs to the model whose instanced
  sibling program is cooked.
- The sort key's bit layout lives once, in `command_buffer_builder.h`
  beside `DrawKey`. Render prep, the sort and the flush use the published
  constants and accessors; a copied shift is rejected by
  `tools/check_duplicate_primitives.py`. Its depth field is the draw's
  distance along the view direction over the camera's own near and far
  planes, so an orthographic view and a far plane of any length order
  their draws (`engine_integration_render_prep_depth_order`).

## Physics

Public joint names follow their conventional degrees of freedom,
anchor-frame, limit and motor semantics; a simpler constraint takes a
different public name. Correcting serialized joint behavior requires an
explicit behavior version, a migration policy, and before/after tests.

Physics talks to the world only through `PhysicsWorldView`; shape payloads
live in the World-owned `PhysicsContext`.

The broadphase is a fixed 4 m spatial hash. Each collider's bounds are
grown by its travel over the step, the same way when inserted and when
scanned, and a pair reaches a narrow phase only when the grown bounds
overlap; pairs are visited in dense index order, so the result does not
depend on the hash. A collider touching more than 256 cells goes to an
overflow list tested against every collider, never dropped.

## Scripting

Do not break the Lua API without tests and doc updates. Validate stack
usage; preserve traceback, sandbox and hot-reload behavior. Scripting
consumes the engine only through sanctioned bridge APIs — never core or
runtime internals.

Every script runs in a namespace of its own, and the API it reads is
read-only in the VM ([0029](decisions/0029-every-script-has-its-own-namespace.md)).
`scripting/src/script_namespaces.h` owns both: the namespaces, the
sealing of the shared API, and the host-function lookup the engine's
by-name calls use. A binding that reads a script's global by name goes
through `push_host_global`, never `lua_getglobal`, which reads the
sealed table no script writes. The read-only bit is a configure-time
patch of the fetched Lua source (`cmake/patch_lua.cmake`).

Scripting reaches the runtime through one function table per domain,
each with its header under `engine/scripting/services/`: World access,
camera, random, navigation, physics, timers, entity pools, audio, saves,
and assets and scenes. The runtime fills them all as one
`RuntimeServices` (`runtime/src/scripting_bridge.cpp`, its audio table
from `scripting_bridge_audio.cpp`, the World table's component access
from `scripting_bridge_components.cpp`, generated from the component
registry), and the binder
hands each binding file only the tables it includes. World access is open
to every binding; any other domain a file calls is listed for it in
`tools/check_module_deps.py`, which rejects the rest. Core sits below
scripting, so bindings call its input, touch and console APIs directly,
but each such core system is open only to the files listed for it there
(the input bindings, the touch bindings, scripting's console commands,
the component views' and the deferred queue's use of the reflection
schema);
leaf utilities such as logging and string handling are open to all.

Scripts reach components by registry row, never by a per-type entry:
the World table's `read_component`, `write_component` and
`remove_component` take a row the reflected name resolves to, and the
deferred queue (`scripting/src/deferred_mutations.h`) carries one record
shape for every type. A write applies at once in the World's mutation
phase and otherwise queues for its next flush; a read sees the newest
queued write. A component type that joins the registry is reachable from
every setter, view and queued write with no code of its own.

A call into script code goes through `traced_pcall`
(`scripting/src/binding_util.h`), whose message handler appends the call
stack while the failing frames still exist; a failed coroutine's trace is
read from the coroutine, which keeps its frames. A traceback built after
`lua_pcall` returns describes only its own caller
(`engine_unit_lua_error_diagnostic`).

A script's chunk is named by the path the script was asked for, such as
`assets/scripts/<name>.lua`, never by its file on disk. So an error, a
traceback, `print` and the debugger name it as the project does, wherever
the project's folder is (`engine_unit_lua_error_diagnostic`).
`scripting/src/script_chunk.h` owns finding a script's file and naming its
chunk. Lua cuts the front off a chunk's name past `LUA_IDSIZE` bytes, so
`cmake/patch_lua.cmake` also raises that to hold the longest path a script
component takes. A debug client knows files by their path on disk, and the
debug server translates between the two where it reads and answers it
(`scripting/src/dap_source.h`: `engine_integration_dap`).

Every script-reachable filesystem path is VFS-jailed as defence in depth:
relative, forward slashes, no drive designators, no `..`. Script chunks
and their hot-reload watches resolve through the VFS mount when the
path's prefix is mounted, so scripts load from the configured asset root;
a path under no mount is read relative to the working directory (the
form tests use), still inside the jail. `dofile` and `loadfile` are
absent from the sandbox and `load` accepts text only.

## Shared code

- Private headers in `src/` are the established pattern for module-internal
  APIs. Keep using them; do not move them into `include/`.
- Shared utilities go in `core`. One concept with one owner, lifetime and
  failure model has one implementation: see the `consolidate-primitive`
  skill before writing a second handle table, hash, string copy, ring,
  file reader or path check.
- Code outside `core` reads a file by its virtual path, through
  `core/include/engine/core/vfs.h`. Asking for the OS path behind it works
  only while every asset is a loose file, never from a package.
  `tools/check_vfs_bypass.py` refuses a new call that does, and its baseline
  counts the older ones: the editor's, which writes and moves a project's
  loose files, and the loaders that still have to change.

## Modules

One paragraph each: **where code lives, not what works.** A subsystem
named here may be partly or wholly unreachable — the tracker is the source
of truth for that, and the test list for what is actually held to a
contract. The code is the detail. Each paragraph is wrapped at 79 columns;
an edit rewraps only the lines it touches, so changes to different parts
of one module meet on different lines.

### `app/`

Editor entry point; whole-archives the editor so its bridge registers before
bootstrap. Its loop boots the engine on the project named on the command line,
or on none (the project hub), and after each run boots it again on the project
the run switched to, until a run ends by quitting. Bootstrap and the pipeline
name each stage of opening a run as it begins
(`engine/runtime/loading_progress.h`), and the editor bridge's
`present_loading` draws and presents it on a splash: the window, small and
borderless (`core::platform_begin_splash`) and shown from the first of those
frames until the editor's own first frames are drawn, then hidden, given back
its own size and frame, and revealed again at the stored geometry or that size.
No layout is stored before then, and a default one is laid out again in the
main window
(`engine_integration_project_loading_screen`,
`engine_unit_platform_window_frame_window`).

### `player/`

The player (`engine_player`): opens a project, boots the engine in player mode
(no editor bridge, the startup scene loaded and required before the first
frame, so no game code runs on the bootstrap World, and kept back until it can
show whole: the start-up hold under `runtime/`) and runs it, windowed or
headless, for a frame budget or until quit; the web share page. Links
`engine_runtime` only, which `tools/check_module_deps.py` holds for both its
includes and its CMake links.

### `core/`

Bootstrap/config, the command-line parser every executable shares, platform
(SDL glue in `platform.cpp`, the mouse capture and cursor modes in
`platform_cursor.cpp`, the keys, text and pointer steps an agent or a test acts
with in `platform_synthetic_input.cpp`, one pointer step handed over each time
the event queue is drained, the file dialogs in `platform_file_dialogs.cpp`, whose
answers arrive with `/` separators as the platform's other paths do, the local
calendar time every timestamp reads in `local_time.cpp`
(`engine_unit_local_time`), the app-drawn window frame in
`platform_window_frame.cpp` (the OS title bar and border off while the OS still
moves, resizes, snaps and maximizes the window through the title bar layout the
app publishes each frame, the minimize, maximize and close commands, close
posting the OS close button's Quit, the window menu on a right-click of the
caption and, on X11, whose window manager takes the presses, a double-click on
it maximizing or restoring; with `platform_frame_windows.cpp` adding on Windows
what a native frame does that SDL's borderless window leaves out: a maximized
window filling its monitor's work area, the taskbar left shown and two pixels
kept for one that auto-hides, the maximize button named to Windows for Windows
11's snap layouts, and DWM's shadow and rounded corners:
`engine_unit_platform_window_frame`,
`engine_unit_platform_window_frame_window`), the icon a window is given on
Linux, where it carries its own, in `platform_window_icon.cpp`, the user's
documents folder and a folder shown in the system's file manager in
`platform_desktop.cpp` (`engine_unit_platform_paths`), and the OS services that
do not use SDL -- environment, random bytes, process memory, console attach,
the save directory -- in `platform_os_windows.cpp` or `platform_os_posix.cpp`,
whichever CMake selects; paths, the capability row per platform (Windows,
Linux, macOS, web, iOS, Android: main-loop ownership, threads, audio unlock,
whether the main thread may block, touch), the typed native window a render
backend reads, the run-loop host that runs the frames or hands them to an
OS-owned loop, platform events, touch, the mouse capture a camera drag holds
and the cursor mode a game asks for (`engine/core/game_cursor.h`: held while
the game has focus, Visible otherwise, freed on Stop:
`engine_unit_platform_cursor`, `engine_integration_cursor_mode`, and against
SDL's window state `engine_unit_platform_cursor_window`), both let go when the
window loses focus), logging and crash reports, the detected-fatal exit (a
registered recovery hook, the crash report, an error box and a plain exit code
instead of abort), cvars, console (described commands, which a host that
registers one on state it owns takes back with `console_unregister`, the newest
registration winning through `console_register_replacing`:
`engine_unit_console_registration`), input and input maps, VFS, JSON,
atomic and durable file writes, job system, allocators, profiler (named scopes
on the main thread and on every worker, which each thread writes to a track of
its own without a lock and the main thread collects at the frame's end:
`engine_unit_profiler_tracks`; the job system opens one around every job under
the job's name, so a frame has the same scopes at any worker count, whichever
thread a job lands on: `engine_integration_pipeline_cpu_times`; each is
averaged over 30 frames under the scope it runs in:
`engine_unit_cpu_scope_tally`; a track holds 512 of a frame, and those without
room are counted),
reflection, entity handle, service locator, `AssetGuid`/`AssetRef` value types,
mesh and animation asset formats, `Rng`, simulation clock, debug draw, shared
primitives such as `FixedHashTable`, and the engine's icon, whose shapes
`engine/core/app_icon.h` defines once for the editor's windows, the platform's
and the files the executables carry (`engine_unit_app_icon`).

### `math/`

Header-only vectors, matrices, quaternions, transforms, bounding volumes, TRS
decomposition that refuses a sheared, singular or non-finite basis and returns
a unit rotation, shared by the editor and the skeleton importer
(`engine_unit_math`), the blend between an object's model matrices at two
moments, sheared and mirrored ones included, and the rotation of a child below
a mirrored parent (`engine_unit_transform_blend`),
the view frustum every system culls and picks with
(`frustum.h`: planes under either clip depth convention, box, swept-box and
sphere tests, sub-rectangle projections, projection to and from clip space),
the deterministic scalar set (`scalar.h`), the quaternion operations physics,
animation and cameras share (`quat.h`: inverse, rotate_inverse and relative
rotation, shortest-arc nlerp, forward, back, right and up, angle, from_to,
rotate_towards, integrate, which is the physics step's angular integration,
rotation vectors, swing-twist, and Euler angles in all six orders, YXZ the
default: `engine_unit_math_quat_ops`), the interpolation and smoothing laws
every system shares (`interpolation.h`: scalar lerp and its inverse, remap,
smoothstep, move_towards, the critically damped smooth_damp, exp_decay, which
converges at the same rate whatever the step, as the spring arm's lag does, and
angle wrapping: `engine_unit_math_interpolation`), the lens a picture can be
taken with (`camera_lens.h`: `engine_unit_camera_lens`), ray tests (the
ray-sphere test takes its discriminant from the closest approach and its roots
in the stable form, so a thin sphere 10 km away misses a ray passing beside it,
as physics raycasts against spheres and capsules rely on (`engine_unit_math`,
`engine_unit_physics_query`)), component PODs.

### `content/`

Generic asset layer: identity and `.meta` sidecars (an asset's GUID, import
settings and labels; the `importSettings` block is read as the settings of the
asset's own type, which `asset_import_settings.h` names for every row of the
asset type table, so a type added without a decision does not compile: a mesh's
feed its cook key, a texture's its load, a sound's its decode; a folder's
sidecar holds one block per type, and `import_settings_resolve.h` gives an
asset its own block, else the nearest enclosing folder's below the project
root, else the defaults (`engine_unit_import_settings_resolve`); and a block on
a type with none, or a block version newer than the build's, is malformed
(`engine_unit_asset_sidecar`); labels, which only the editor's asset search
reads), the `.project` document (a project's identity, roots, scene list,
startup scene, optional Lua sandbox limits, optional collision
layer names and layer collision matrix, an optional largest save slot, and the
packages it depends on; refused whole on any unknown, repeated, missing or
ill-fitting field), the asset catalog (the one record of every asset's path,
identity, type and dependencies, with a change generation; what is content is
one predicate, `is_hidden_content_path`, which hides a path with a component
starting with '.' or ending with '~' (a `Samples~`-style folder, the project
template's), and the mount walk, identification, cook stamps, the
asset browser and the path pickers all ask it (`engine_unit_asset_catalog`,
`engine_integration_asset_packer_init_meta_hidden`,
`engine_unit_editor_asset_index`); it grows in pages as assets are catalogued,
up to a configured limit, and reports its memory under the Assets tag; a search
by type and path filters inside the catalog over every record, keeps the
matches whose paths sort first and counts the rest, so a reference picker
reaches any asset in a project of any size (`engine_unit_asset_type_query`))
and the mount walk that fills it from the asset type table (a file a cook stamp
lists as its output takes the identity the stamp records whatever its suffix,
so a cooked model prefab needs no sidecar:
`engine_unit_asset_catalog_cooked_documents`; the same per-file step takes in
one finished cook's outputs from its stamp, so the editor's Reimport catalogues
a first cook without walking the mount again:
`engine_unit_asset_catalog_cook_outputs`), cook contract and cook-stamp
validation (torn, mixed, newer-schema and foreign-tool cooks are refused, while
a material or prefab a cook made may hold what its author saved there:
`engine_unit_asset_generation_check`),
provenance, dependency edges (a material's parent and textures, a cooked
output's cook-stamp dependencies, and the reference index of
`asset_references.h`: every asset a scene, prefab, material or animation
controller names, recorded when the catalog is filled and again when the editor
saves the document, read by one scanner that Find Usages shares) with change
notification (a change reaches every dependent, transitively, found by scanning
the forward edges), the closure of everything an asset needs
(`collect_asset_closure`), what it takes to bring a folder that
another program changed up to date (`content_walk.h` is the one walk of a
content folder, which passes over a folder in it that cannot be read and says
which: `engine_unit_content_walk`; `asset_identification.h` gives each new file
and folder its `.meta`, for the editor and `asset_packer --init-meta` alike, but
for one still being written or made by a cook:
`engine_unit_asset_identification`; and, for the editor, another identity to
each copy that came with the `.meta` of its original, told from that by the
record of what each path held the last time, `known_identities.h`:
`engine_unit_asset_identification_copies`, `engine_unit_copied_identities`,
`engine_unit_known_identities`, one of the records that `line_record.h` keeps
and never takes for whole when they are damaged: `engine_unit_line_record`;
whether a file no cook stamp lists is its
author's, or that of a cook which has not finished or whose stamp is gone, is
one rule, `document_maker` in `asset_provenance.h`:
`engine_unit_asset_provenance`; a cook renamed by hand with its model still
lists the names it had, and `cook_stamp_names.h` is the one rule that tells
where its files and its model are now, a file the rename left out or whose new
name an asset of the author's own has among them, for the catalog, the checks
before a load and the packer alike:
`engine_unit_cook_stamp_names`; walking a mount again adds what is new to
the catalog, and a file that moved with its `.meta`, to another's name even,
keeps its record and id, as does what a model was cooked to and renamed with,
while a new file at an old name takes over no record of a model that is still
there: `engine_unit_asset_catalog_rewalk`,
`engine_unit_asset_catalog_renamed_cook`;
`content_signature.h` tells that a folder changed without opening a file in it,
and that what a cook read or made did by its stamp alone:
`engine_unit_content_signature`), runtime staleness warnings for a cooked asset
whose source or cook dependency changed (the cook's records name those files
relative to themselves, so the check holds from any working directory and after
the set moves, or is renamed, with its source;
`engine_integration_asset_runtime_stale_warning`), the reload contract every
hot-reload executor follows (prepare, validate, commit or roll back, record the
asset's reload generation, notify dependents), transition queue, async streaming
on worker threads.

### `physics/`

Bodies (dynamic, kinematic and static; a kinematic body follows its velocity
exactly and meets contacts as immovable, and a script teleport never takes a
body out of the simulation; a body at rest sleeps, and wakes when a fast body
hits it, when gravity changes, or when a collider near it is destroyed, removed
or teleported, so nothing hangs over a support that is gone
(`engine_unit_physics_wake`)), colliders (a pair neither side of which can move
is skipped before the narrow phase and reports no collision event, as in Unity,
Jolt and Box2D (`engine_unit_collision_frame_events`); a trigger collider has
no response, mass, CCD or query hits, and each resolve diffs a persistent,
identity-sorted overlap set into enter and exit events drained with the
collision pairs once per rendered frame (`engine_unit_physics_trigger`)),
convex hull, heightfields, triangle meshes (a TriMesh collider's triangles in a
shared, reference-counted mesh with a median-split BVH laid out the same on
every platform, `tri_mesh.h`; static geometry only; the narrow phase, CCD, the
queries and the character move meet it, and a heightfield's cells, one triangle
at a time through `tri_mesh_world.h`, never by its bounds), CCD, contact
manifolds and solver, joints, queries (each filtered by a layer mask alone),
materials, primitive hull builders, diagnostics, and the kinematic character
move (collide-and-slide of an upright capsule with step-up, slope limit and
ground snap, its contact normals from a GJK closest-point query and its footing
from the face under the contact; `engine_unit_character_move`). One pair filter
serves resolve, triggers and CCD: each collider's layer in the other's mask,
and the World's layer collision matrix letting their layers meet; the matrix is
run configuration the World's owner installs, kept through every scene load and
Stop restore (`engine_unit_collision_layer_matrix`).

### `navigation/`

The navigation mesh (Unity's NavMesh, Godot's NavigationMesh, without Recast):
a bake that samples the level column by column through a caller's sampler,
keeps the surfaces an agent of the settings' height can stand on (headroom,
slope limit, up to four levels a column, so a bridge and the floor under it are
both kept), links neighbours within the climb, erodes by the agent radius with
a two-pass chamfer distance as Recast does, and merges the rest into
axis-aligned rectangles with portals between them; and the queries,
allocation-free once a `NavQuery` is sized: snapping a point onto the mesh, A*
over the rectangles and a funnel through their portals into a path of corners.
The bake and the queries are deterministic (`engine_unit_nav_mesh`). A mesh is
stored as a `.navmesh` document (little endian, checksummed; a damaged, cut-off
or other-version file is refused).

### `renderer/`

Asset database of GPU-side resource records and asset manager (residency, LRU
eviction over the `asset.cache_size_mb` budget; what an asset is and where it
lives is the content catalog's, which the renderer reads and never owns),
mesh/texture loading, texture hot reload (which also recovers a texture that
failed to load), mesh hot reload (a used mesh whose `.cookstamp` is not the
one it was loaded from, or failed to load from, reloads staged, keeping the
previous mesh when the new one does not load; a streamed load carries the time
of the cook it read, so one that lands right after it is seen
(`engine_unit_streamed_mesh_reload`);
`engine_integration_pipeline_mesh_hot_reload`), neither of which takes a file
that is gone for an edited one, so what was loaded from it stays
(`engine_unit_texture_hot_reload`), the built-in shapes (`mesh_primitives.h`,
which says how an image lies on each) and the one upload every mesh goes
through, which gives a mesh without texture coordinates (0, 0) at every vertex,
since bgfx feeds a shader the start of the vertex, its position, in place of an
attribute it lacks (`engine_unit_mesh_tex_coords`,
`engine_integration_shape_textures_gpu`), materials (loader, writer, parent inheritance with per-field
override masks, re-resolved through the catalog's edges when a parent or
texture changes; a material owns its textures, so a texture no material names
any more gives back its record and its device texture; Alpha Mode is glTF's:
Mask cuts out at the cutoff and stays opaque, and Blend composites with alpha =
opacity x the opacity texture in the transparent half whatever the scalar
opacity (`engine_integration_render_prep_alpha_mode`,
`engine_integration_alpha_blend_gpu`); base colour and emissive maps are sRGB,
as glTF defines them, and load as sRGB textures the device decodes to linear
light with mips averaged in linear light, while roughness, occlusion and
opacity maps stay linear; a file keeps the colour space its first slot loaded
it in, and a use of the other space logs a warning, unless its import settings
name the colour space it holds (`engine_integration_srgb_texture_gpu`,
`engine_unit_texel_downsample`); a texture's import settings, in its `.meta` or
inherited from a folder's (colour space, generated mips, linear or nearest
filtering, repeat or clamp), decide how it is created, a mipmapped linear one
sampled anisotropically while `r_anisotropic_filtering` is on, and editing
them, or the folder's, reloads it as an edited image does
(`engine_unit_texture_loader_handles`, `engine_unit_editor_import_settings`);
the tonemap ends in the exact sRGB encode, not a 2.2 power; material, light and
mesh colours are stored linear, and the editor's colour fields show and pick
their sRGB encoding through the same transfer function,
`math/include/engine/math/color_space.h`, so a swatch matches the surface drawn
(`engine_unit_editor_linear_color`)); emission is authored in HDR and the
G-buffer keeps it in a float target, clamped to the half-float range so every
device stores the same value, so a surface emitting above 1 glows and
blooms when deferred-shaded as it does forward-shaded
(`engine_integration_deferred_emissive_hdr_gpu`), the particle pass (a view's
`ParticleDrawList`, filled by the runtime, drawn as instanced camera-facing
billboards after either path's surfaces and before post-processing, alpha
batches far to near, depth tested against the opaque scene and softened against
the G-buffer's depth on the deferred path: `engine_integration_particles_gpu`),
the decal pass (a view's `DecalDrawList`, filled by the runtime's
`SceneDecals`, drawn after the G-buffer as each decal's box, which finds the
surface behind each pixel from the G-buffer's depth and layers and covers its
albedo's colour while its alpha keeps the metallic, so the lighting shades
the decal as the surface; the forward path draws none:
`engine_integration_decal_gpu`),
the cluster DAG a dense mesh cooks into for virtualized geometry
(`cluster_dag.h`: clusters of up to 128 triangles, groups of up to four
simplified together by quadric edge collapse with their outer border and the
mesh's open border locked, pass after pass up to a few roots, the crack-free
cut a view selects on the CPU, and its cooked byte form, the same on every
platform: `engine_unit_cluster_dag`; nothing cooks or draws it yet), shader
system, shading programs' own parameters (`program_parameters.h`: a program
declares up to sixteen values and five textures beyond the physically based
set, the textures taking the material units 0-4, or for an authored surface,
whose wrapped pass samples those itself, two textures on units 5 and 6
(`kAuthoredSurfaceTextureUnits`); a material carries a parameter
block of values for them; and the forward flush uploads the block, else each
default, to that program's draws only, a declaration past either cap refused by
name: `engine_unit_program_parameters`; a material document authors values by
name under "parameters", numbers, two- to four-component vectors and textures,
inherited through its parent chain like every other field, and each loaded
material whose chain authors any is bound to a block for its program, a value
the program does not declare, or declares as another type, logged and left out;
a save given the material's values writes them by name in byte order, and one
not given them carries the document's: `engine_unit_material_parameters`; the
material editor lists each value the program declares, editing an inherited
one makes it the material's own, and the edit is one undo step that Save
writes: `engine_unit_editor_material_edit`), the `RenderDevice` contract with its
bgfx and null backends (its pipeline state is depth, five blends, front or back
culling, stencil into a Depth24Stencil8 target where `caps.stencil` says the
device has one, and a scissor clipping a pass's clear and draws, each drawn and
read back by `engine_integration_device_state_gpu`; a pass culls a mesh's own
sides, and the draw of a mirrored one, whose model matrix has a negative
determinant, tells the device that its front faces wind the other way
(`front_face.h`), so it batches apart from the plain ones
(`engine_unit_command_buffer`) and every pass draws it the right way out:
`engine_integration_mirrored_draw_gpu`; the device
reports the frame a swapchain reset applies to, whose off-screen output has
been seen not to land on Direct3D 12, and nothing rendered once and kept is
taken from it: the cached shadow cascades and local maps, which are also never
kept from a pass the device dropped an operation from, the BRDF lookup, the
environment bakes and the reflection-probe captures wait for the next frame
(`engine_unit_shadow_caster_flush`, `engine_unit_local_shadow_cache`,
`engine_unit_command_buffer_ibl_bake`,
`engine_unit_reflection_probe_bake`); the bgfx texture table holds bgfx's own
4,096 textures less the invalid slot, the engine's render targets included, and
a texture the device has no room for is refused by the loader, with one error
naming the capacity, before its file is read
(`engine_unit_texture_loader_handles`); the target table holds 255 render
targets, and bgfx is built with two frame buffers for each, since it keeps a
destroyed one until the frame ends and a resize makes a view's targets anew
within one: `engine_unit_render_device_bgfx`), command buffer frontend and
backend,
the one way a pass binds its render target (`pass_target.h`: the target with
the rectangle the pass draws into, and its state when it has one, since every
bind opens a fresh device view that would otherwise inherit an unrelated pass's
rectangle; the load and store ops of its colour and depth, from which the bind
derives the pass's clears; `check_duplicate_primitives` rejects a bare bind and
a clear outside the declaration; the formats of its target, one of
`target_formats.h`'s declarations, which each target is made with too, so a
format has one owner, and which the bind asserts equal what the device reports
of the target (`engine_unit_pass_target`, `engine_unit_render_device_bgfx`, and
every pass the GPU tier runs on bgfx); and how it lets go
of targets, once for a run of them such as a bake's cube faces, since one frame
holds a bounded number of views: `engine_unit_command_buffer_ibl_bake`), the
frame's pass
table (`frame_pass.h`: each pass of a view's flush a row
naming the frame resources it reads and writes, run in order, and checked
before a backend's first view draws, so a pass reading what no earlier pass
writes is reported by name: `engine_unit_frame_pass`; a pass may own state, its
programs, buffers and scratch, and state for each render view, its targets,
which the table's pass set places in fixed blocks, builds before the first view
draws, rebuilds after a shader reload and releases, so a pass is a row and a
file with no member on the backend, as the shadow, particle, decal, SSAO, velocity,
temporal AA, debug overlay, G-buffer, deferred lighting, forward path, depth of
field, motion blur, bloom, auto exposure, tonemap, FXAA, overlay and present passes are
(the shadow maps the lighting samples stay on the backend), the frame setup
choosing the deferred path only while both of its rows can draw
(`engine_deferred_available`) and the other rows that draw forward (the
forward-over pass, the scene captures, the reflection probe bakes) reading the
forward path row's programs (`engine_forward_programs`); a pass no view can be
finished without, the forward path and the tonemap, is required, so a backend
whose set lacks one fails as a failed init does, its report naming the program
(`engine_integration_tonemap_required_gpu`), and losing one on a reload is an
Error; shaders that were never cooked fail the backend before any program is
loaded, with one report (`engine_integration_renderer_backend_failure`);
the deferred path's G-buffer a row of its own ahead of SSAO, SSAO, bloom and auto
exposure writing their occlusion, chain and adapted exposure as frame resources
the passes after them read, the deferred and forward paths ending at their
opaque surfaces, with the sky and the forward draws over them (the deferred
path's leftover opaque runs and every path's transparent tail) rows of their
own after either, sharing the forward draws (`forward_draws.h`), the Game
view's present a row of its own after FXAA, which draws black in place of an
image the view holds back, and the frame setup reading the temporal AA row's
state for its projection's jitter (`engine_view_jitter`); every enabled test is
asked before the first pass runs, so each pass knows what the passes after it
read, a test cannot depend on what an earlier pass of the frame did, and the
velocity pass draws only while one reads it: `engine_unit_frame_pass_set`),
render views (the Game
view the pipeline always renders, the editor's Scene view and the small Warmup
view, which is shown nowhere and the runtime's pipeline warm-up draws into,
each with its own camera, size, pass resources, history and cascade atlas,
sharing programs, the spot and point shadow maps and environment maps; one the
device has no room to make targets for draws nothing until it has:
`engine_integration_render_views_isolation_gpu`; the frame's stats count the
Game view's draws, or the Scene view's while the Game view draws none:
`engine_integration_pipeline_render_views`), pass
resources (a view's
own targets and the view-sized resolves its passes make take their textures
from the view (`view_textures.h`), which hands a target one it already holds
of the same description when no holder's frame resource lives across the
same rows, each frame resource living from the first row that names it to
the last, or through the flush for the view's image and the shadow maps: the
final colour shares the G-buffer's albedo, and the depth-of-field and
motion-blur resolves its normal and emissive: `engine_unit_frame_pass`,
`engine_unit_pass_resources`, `engine_unit_render_device_bgfx`), shadows (each
directional cascade is cached in its view's own atlas while its key, over the
light, its matrix and the casters that reach it, is unchanged, so two views
drawn every frame both reuse theirs, and a posed skinned caster or a plant
swaying in the wind redraws only the cascades it reaches; the spot and point
maps belong to the frame, a light keeping its slot while it stays among the
nearest casters, and each spot map and point face is drawn once and reused by
every later view and frame while its key, over the light and the casters in its
range, in any order, is unchanged: `engine_unit_local_shadow_cache`; each
cascade, spot map and point face draws only the casters whose bounds reach it,
a cascade keeping those between it and the light and a local map those inside
the light's range, and every shadow draw counts in the frame's stats:
`engine_unit_shadow_caster_flush`; every map draws a caster as the lit passes
show it in the same frame, in its pose and bent by the wind:
`engine_unit_shadow_caster_motion`, `engine_integration_shadow_motion_gpu`; the
deferred and the forward lighting read the maps through one set of lookups,
`shadow_lookup.sh`, whose parameters `renderer/src/shadow_lookup_params.h`
fills: `engine_unit_shadow_lookup_params`; each tap is compared with the depth
the lit surface has there, less a few of the map's texels, so that nothing
shades itself and a shadow reaches from the foot of what casts it to its true
end, and is weighed by how much of a square two texels wide it covers, so that
a shadow's edge fades evenly between the map's texels:
`engine_integration_shadow_start_gpu`), light culling, sky and IBL (a set
environment cubemap lights the scene under every sky model; the light a
surface takes in from an environment is summed over all of it, in two small
copies drawn for the bake, so that a sun smaller than a texel lights every
surface evenly: `engine_integration_environment_sun_gpu`; a reflection probe
captures its surroundings into its own environment, baked one probe per frame
when it appears, changes, sees a new sky, or a bake is asked for, and lights
the views whose camera is inside its box, the smaller box winning, with
optional box projection: one environment per view, since a second one's two
cubes do not fit the one sampler unit of sixteen the deferred lighting shader
has free; whatever draws into a cube map, an environment's bake, a probe or a
point light's shadow, sees each face through the camera of
`renderer/src/cube_faces.h`, which turns the picture the way a lookup reads it
on the device: `engine_unit_cube_faces`,
`engine_integration_environment_faces_gpu`,
`engine_integration_point_shadow_faces_gpu`), directional lights (up to four,
shaded alike on the deferred and forward paths, the first casting the cascades;
`engine_integration_deferred_directional_lights_gpu`), scene captures, forward
lighting (the forward program holds eight point and eight spot lights, so past
that a forward draw, or an instanced batch, takes the local lights whose range
reaches its bounds, nearest first, as Unity's forward path picks per object;
the deferred path's tile table lights everything
(`engine_unit_scene_capture_flush`)), skinning (a skinned mesh is posed on
every path that draws it: the G-buffer, every forward pass with its shading
model's skinned program, scene captures and the shadow maps, which pose it
whether or not the deferred path is available), dynamic resolution, post stack
(temporal anti-aliasing while `r_taa` is on, which jitters each view's
projection by an eight-point Halton sequence and resolves the frame into the
view's own history, read through the nearest surface's velocity where a mesh
that moved since the last frame wrote one (the velocity pass draws each draw
render prep marks with `kPassVelocity` into the view's velocity target) and
otherwise reprojected by depth through the camera's motion, then clipped to the
frame's neighbourhood so nothing that moves or goes leaves a trail, in place of
FXAA, which runs on every frame it does not resolve while `r_fxaa` is on:
`engine_integration_fxaa_gpu`, `engine_integration_taa_gpu`,
`engine_integration_taa_deferred_gpu`,
`engine_unit_taa_jitter`; then the view's depth of field, a thin-lens circle of
confusion per pixel gathered as bokeh at half resolution with far blur kept off
what is in focus in front of it and near blur spread over what is behind:
`engine_integration_dof_gpu`; then the view's motion blur, each pixel smeared
along its motion over the shutter's share of the frame, a moved mesh's motion
from the velocity target or else the camera's from its depth, by McGuire et
al.'s reconstruction filter over sixteen-pixel tiles, unless the image does
not follow on from the view's last one: after a cut, which the frame pipeline
hears from the camera manager and hands on in `RenderViewDesc::cut`, a frame
the view drew no scene in, or a change of the projection's kind:
`engine_integration_motion_blur_gpu`,
`engine_integration_pipeline_view_continuity`; then bloom, the bright part of
the image blurred down a chain of levels and back up it, the chain's last
level 16 rows tall at every drawable size and each level above it twice the
one below, so the glow is the same share of the view from 800 x 600 to 8K and
at every render scale: `engine_integration_bloom_extent_gpu`,
`engine_unit_bloom_chain_layout`;
then auto exposure, then each
view's finishing: its exposure, its display transform -- Reinhard, ACES,
Uncharted 2 or Khronos PBR Neutral -- and an optional LUT-strip colour grade,
from the view's `ViewPostSettings` or, with none, the cvars:
`engine_integration_post_profile_gpu`; every one of these passes reads the
HDR image through one guard, `engine_assets/shaders/bgfx/hdr_guard.sh`, a NaN
channel reading as 0 and the rest clamped to the half-float range, so a pixel
past that range, which one device stores as Inf and another as its largest
value, stays one bright pixel and never spreads through a blur, the temporal
history or the exposure average: `engine_integration_post_nonfinite_gpu`),
and last the view's overlay layers, the draws render prep marks with `kPassOverlay` and keeps out of
every other pass, drawn in their authored colour over whichever target
holds the finished image, after FXAA and before the present:
`engine_integration_overlay_layer_gpu`), GPU profiler (the renderer labels what
it opens on the device with its view and its row of the frame pass table, `game:
bloom`, which is the bgfx view's name in a graphics debugger's capture too, in
every build configuration; bgfx times each view, on Vulkan those that only
dispatch since a local fix (`engine_integration_compute_dispatch_gpu`), and
`gpu_pass_timeline.h` credits every answer to the pass that had the view in the
frame it is about and counts a frame once all of its answers are in, so the
passes' times and what ran outside them make the frame's:
`engine_unit_gpu_pass_timeline`,
`engine_unit_render_device_times`, `engine_integration_gpu_pass_times_gpu`; the
timers run only while `r_gpu_times` is set or the Profiler is open, since bgfx
ends Vulkan's render pass at every view it times:
`engine_unit_gpu_profiler_passes`; bgfx has none for Metal's passes, which are
reported as unsupported), GPU memory accounting
(the device counts the textures it holds, render targets' included, and the
bytes bgfx sizes each one's storage at, and the buffers it holds, storage
buffers' included, and the bytes their GPU storage takes, a vertex buffer's
once a geometry realizes it and a stream buffer's never; the frame stats carry
them to the Profiler's GPU textures and GPU buffers rows, the stats overlay and
`gpu_memory`: `engine_unit_render_device_bgfx`; beside them stands the driver's
own count, where it gives one, of what this process has in use on Vulkan and
Direct3D 12 and every process on Direct3D 11:
`engine_integration_gpu_pass_times_gpu`), frame pass accounting (each
render-target bind and compute pass takes one of the device's views, so a frame
may open 254 passes and one past that draws nothing; the device counts each
frame's passes and the peak, and the Profiler's Frame passes row and
`frame_passes` show them against the budget, which the renderer's worst frame
-- all three views, every post effect, eight shadowed lights, eight scene
captures, a probe bake and particles -- stays inside:
`engine_integration_frame_pass_budget_gpu`), device call accounting (every
bind, parameter upload and draw is an indirect call through the device's
table; the device counts each frame's, `device_calls` shows them, and what one
more draw adds stays inside `kDeviceCallsPerDrawBudget` on the forward and the
deferred path: `engine_integration_device_call_budget_gpu`), pipeline keys
(`pipeline_key.h`: what a backend that builds pipeline objects ahead of time,
as Vulkan, Direct3D 12, Metal and the SDL3 GPU API do, builds one from, the
program, the vertex input, the topology, the render state without the stencil
reference, and the bound target's formats, which the pass declared; the bgfx
device derives each draw's from its records of the binds and counts each
frame's distinct keys, which `device_pipelines` shows:
`engine_unit_pipeline_key`, `engine_unit_render_device_bgfx`), compiled
pipelines kept between runs (`pipeline_cache.h`: bgfx asks for the stored form
of each pipeline it is about to create and gives back what the driver made of
it, which one file for each backend and GPU holds in the per-user directory.
The file is written once, when the device ends, and read once, when it starts;
it serves only the driver version, bgfx version and pointer size it names, and
every byte is checked before a driver sees it, because a driver may crash on
damaged or foreign data. Vulkan's draw pipelines and all of Direct3D 12's go
through it; OpenGL's programs do not, since bgfx would take one the driver
refused for linked: `engine_unit_pipeline_cache`,
`engine_integration_pipeline_cache_gpu`), screenshots (the next presented
frame, or a rectangle of it, read back and saved as a PNG through the staged
atomic write, with the result reported and logged).

### `audio/`

Sound handles (a loaded sound is decoded PCM shared by path, a reference per
load, resampled and folded to mono as its import settings, its `.meta`'s or a
folder's, ask when it decodes (`engine_unit_audio_import_settings`)), bus
groups, a voice pool whose voices are made once and re-pointed per playback
(playing allocates nothing; every playback, `play_sound` included, is a pooled
voice on its bus, so plays layer and bus volumes apply; `play_voice` returns a
generation-checked handle that moves, re-gains, pauses and stops one voice, as
an emitter needs, and the whole mix can be held, silent and standing still:
`engine_unit_audio_voice`), 3D listener, streaming music,
decode budgets, hot reload (a loaded sound whose file time changed decodes
again and swaps in under the same handle, its voices stopped, or keeps the old
decode when the new file fails or there is none:
`engine_unit_audio_sound_reload`). The
runtime's play session owns the audio its scripts load: its end unloads every
sound and stops every voice and the music
(`engine_integration_play_session_audio`). Decodes WAV, Ogg Vorbis, MP3 and
FLAC (`kLoadableSoundExtensions`, the same set as the asset table's Sound row).

### `scripting/`

Lua runtime and sandbox (every entity hook dispatched in ascending entity
index, the scene file's order, never the script component array's edit-history
order, and each entity's behaviours in list order, each with its own begin,
fault and end state: `engine_integration_script_behaviours`), DAP debugger, hot
reload with state persist, generated bindings, the service namespaces
(`Physics`, `Audio`, `Scene`, `Input`, `Time`, `Random`, `Debug`, `Navigation`,
`Assets`), each member the `engine.*` function one table's row names
(`service_namespaces.h`: `engine_integration_lua_service_namespaces`), a module
table of 1,024 distinct script files (entity scripts and `engine.require`
modules) found through a hash index, which refuses the next file and names each
refused file once (`engine_integration_script_module_cache`), per-domain
binding translation units, script properties (the static scan that reads a
script's literal `properties` table without running it, shared by the editor's
Inspector, and `engine.get_property`, which answers the calling behaviour's
override, or the first declaring behaviour's for another entity, or the
module's default: `engine_unit_script_property_scan`,
`engine_unit_script_property_parity`,
`engine_integration_lua_script_properties`), the vector and rotation values
(`vec2`, `vec3` and `quat`: immutable userdata whose every operation calls the
math library's owner in single precision, accepted by every binding that takes
a point, direction, colour or rotation beside the loose numbers it always took,
`lua_math_values.h`) and the interpolation functions on `math`
(`interpolation_math_library.h`; `engine_unit_lua_math_values`), the run-scoped
game-state label, and the `spawn` console command. Gameplay itself (players,
rules, cross-scene state) is written in scripts, as in Unity and Godot.

### `runtime/`

Public bootstrap/run/shutdown (which puts the config's Lua sandbox limits on
the VM before creating it), `open_project` (a project's directory or `.project`
document to the config that runs it, its script limits or the engine's
defaults, its collision layers, its save limit and its packages included;
bootstrap makes the layers and the save limit the running ones and the pipeline
installs their matrix on its World; bootstrap mounts each package at
`packages/<name>` and catalogues it after the project's content, reporting an
asset that claims an identity another mount holds), running with no project
open (`configure_without_project`, only `engine/` mounted), `create_project` (a
new project from a template, staged and moved into place whole), the
project-switch handoff a run leaves its executable, the frame pipeline (which
owns the engine's one content asset catalog and hands it to every consumer;
`catalogue_engine_content` fills it with the engine's, the project's and each
package's content and the built-in meshes, the one walk engine_validate's
catalog takes too), the refresh of the open project's asset folder
(`project_assets.h`: identities for new files, the catalog, what was loaded from
a file that moved, and the reference index: `engine_unit_project_assets`), play
recordings (a session's input log with world-hash
checkpoints, and a replay's report of where it diverged), the collider mesh
pass (each frame's Assets stage gives every TriMesh collider the collision mesh
of the asset its reference names, built from the cooked file once per asset
generation and shared; what will not build is logged once per World content:
`collider_mesh_resolution.h`), the navigation mesh bake over a World (its
static colliders, sampled with the physics ray queries; dynamic and kinematic
bodies and triggers are not part of the level: `engine_unit_navigation_bake`),
the scene's navigation meshes (each NavMeshSurface component's volume around
its entity, its agent and the `.navmesh` file its bake wrote, through the one
bake-and-write path and byte-for-byte staleness check the editor and
engine_validate share, `engine_unit_nav_mesh_surface_file`, which the pipeline
reads when the surfaces, their paths or the scene change or a bake asks, eight
surfaces at most, each with its path query sized at load so a script's
`engine.find_path` allocates nothing: `engine_unit_nav_mesh_surface`,
`engine_integration_lua_navigation`), navigation agents (each Nav Agent's
destination, path and speed, held by the pipeline and stepped once per fixed
step after the scripts' `on_fixed_tick`, in storage order, walking through its
Character Controller when it has one: `engine_unit_nav_agent`,
`engine_integration_lua_nav_agent`), particle emitters (each Particle Emitter's
pool, held by the pipeline and stepped once per fixed step from its Particle
System asset, where the pose that step committed has the emitter, deterministic
and allocation-free per step, and laid out for each frame as the renderer's
particle draw list with each asset's texture; played, stopped, cleared and
counted by scripts through the effects services the pipeline makes for its own
emitters, and by the `particle_emitter` agent command, which the publishing run
registers on them and takes back at teardown: `engine_unit_particle_emitters`,
`engine_unit_particle_system`, `engine_integration_carried_particles`,
`engine_integration_lua_particle_emitter`,
`engine_player_mcp_particle_emitter`), camera Post Profiles (the profile each
camera names and the grading LUT it names, loaded through the catalog the first
time the Game view renders from that camera and dropped when the World's
content is replaced, resolved into the Game view's finishing settings:
`engine_unit_camera_post_profiles`, `engine_unit_post_profile`), audio sources
(each Audio Source's voice, held by the pipeline and synced each frame of play
on the audio pool's steerable voices: started on play, kept at its entity's
position, stopped when the source goes, played, stopped, paused and resumed by
scripts and the `audio_source` agent command, and started again on the new
sound when the editor reloads its file: `engine_unit_audio_source_runtime`,
`engine_integration_lua_audio_source`, `engine_player_mcp_audio_source`),
`World` ECS (with the CharacterController component, whose `move_character`
runs the physics character move on its entity's own Capsule Collider in the
Input phase and records grounded and the collision flags; with gameplay tags: a
bounded set of name tokens per entity that `find_entities_by_tag` reads in
entity-index order, `engine_unit_world_tag_set`; with behaviour lists: up to
eight scripts per entity, each with an enabled flag, the bare path the format
always used for one enabled behaviour and an array otherwise, in a pool of
8,192 scripted entities: `engine_unit_world_script_behaviours`; and with script
property overrides: up to 16 values per entity, each naming its behaviour and
property and differing from that script's default, written only when there are
any: `engine_unit_world_script_properties`), scene and prefab serializers, the
subsystem bridges, render prep (each view keeping where it last drew every
mesh, so a mesh drawn last frame with another model matrix carries
`kPassVelocity` and that matrix: `engine_integration_render_prep_motion`), the
pipeline warm-up (`pipeline_warmup.h`: a device makes a pipeline on the first
draw that asks for it, and that frame waits while the driver compiles it, so a
render-prep job looks through the World, some entities a frame and round after
round, for the kinds of draw it holds, by shading program, blending, cut-out,
vertex streams, skinning, overlay and mirroring, and one draw of each new kind
goes, alone and batched, through every pass of the renderer's Warmup view, one
kind a frame; the particles and the decals go first, and all of it again once a
setting changes the passes. A frame whose pass budget the other views have
nearly used up draws none. `pipeline_warmup` reports it and `r_pipeline_warmup`
turns it off: `engine_unit_draw_kind_scan`, `engine_unit_warmup_draws`,
`engine_unit_pipeline_warmup`, `engine_integration_pipeline_warmup_gpu`), the
start-up hold (`startup_hold.h`: a player with a device that draws keeps its
window black, its mix held and its simulation at the first tick while its start
hooks run, the scene's meshes load, its reflection probes are captured and the
warm-up, hurried, gives every kind of draw its pipelines. A scene change a
start hook asks for is made behind it, an agent's messages wait, and the frames
it takes count toward no frame limit. The first frame shown takes one step. A
start that is not ready within `app.startup_hold` seconds shows as it is, with
a warning: `engine_unit_startup_hold`,
`engine_integration_player_first_frame_gpu`), the play session
(`play_transitions.h`: its scripts' end hooks run once, at Stop or with the
run, whichever way the run ends short of a fatal error:
`engine_integration_session_end_with_run`), the
scene environment (the first sky light's environment map, loaded to the
renderer's IBL cubemap when it changes), the reflection probes handed to the
renderer each frame (the eight nearest the camera, captured again when a scene
loads or its asset loads finish), skeletal animation, render interpolation
(what a frame draws between two fixed steps stands at the blend of the matrices
the two composed for it, so a child turned under a stretched or mirrored parent
keeps its shape: `engine_integration_render_prep_between_steps`; lights, foliage
patches, scene captures and particle emitters stand at that blend too, so a
lamp lights the scene from where its model is drawn, and each particle is drawn
between its own last two places: `engine_integration_carried_between_steps`,
`engine_integration_carried_particles`, `engine_integration_between_steps_gpu`;
the editor's frame begins with how far through the step that is, before the
views are drawn, so what it marks in them lies on what they show:
`engine_integration_editor_scene_marks`),
save slots (named per-project files, each a header with its format version,
save time, payload length and checksum before the payload, so damage reads as
corrupt; a slot that did not load is held from saves until discarded, which
moves it aside; a write bound set by the project and a 256 MiB read ceiling; a
pre-slot `save.json` read as the default slot and moved aside on its first
save: `engine_unit_save_data`), timers, cameras (only Camera components feed
the camera manager; a spring arm drives only a Camera's own entity, and with no
active Camera the Game view draws nothing; `camera_view.h` says where a Camera
looks from and at, on an arm or not, for the game and for the mark an editor
draws: `engine_unit_spring_arm_view`; with no time passing, a stopped
editor's Game view cuts each frame to the live camera with its arm at rest,
which is what Play starts from, and a paused hand-over between two cameras
stands still: `engine_integration_pipeline_camera_rest`,
`engine_unit_camera_rest`; a hand-over that takes no time is a cut, across
which no frame stands between the two cameras:
`engine_integration_pipeline_camera_cut`), entity pool, mesh streaming
callbacks and mesh reference resolution, frame pacing.

### `editor/`

ImGui editor: the project hub it is while no project is open (a sidebar of its
pages under the engine's icon, as Unity Hub's is: Projects, with a search, Open
and New Project and a row per recent project with its name over its location and
when it was last opened, which a click opens and whose menu shows its folder,
copies its path or takes it off the list (`editor_hub_projects_page.h`, over
`editor_recent_projects.h`: `engine_unit_editor_recent_projects`); New
Project, the templates the editor ships as cards with a picture of the editor's
own drawing (`editor_hub_gallery.h`), the chosen one's contents beside them
over the name, suggested free in the last project's folder or the user's
documents, and the location; Samples, the sample beside the executable, to
open; and the editor's Preferences at the foot:
`engine_unit_editor_project_hub`; File > Open Project and Close Project
switch through the unsaved-change prompt), session and play lifecycle (Play rebuilds
the World from the snapshot it takes, as Unreal's play-in-editor duplicates the
editor world, so a session never runs on storage shaped by the edit history and
the first Play after an edit matches every later one and the player
(`engine_integration_play_matches_reload`); a project opens on its startup
scene; Recent Scenes is the open project's, kept in its per-user data as Godot,
Unity and Unreal keep theirs, each scene named by its path below the content
root, so one file is one entry however its path was spelled
(`engine_unit_editor_recent_scenes`); a fatal run first saves the unsaved
scene, or the pre-Play snapshot during Play, to the project data `Recovery/`
folder; an unsaved scene is autosaved on an interval to two alternating slots
behind a manifest in the project data `Autosave/` folder, never over its file,
and a session marker there makes the next start after a crash or a fatal offer
the last copy to Recover, Inspect or Discard before the startup scene opens
(`engine_unit_editor_autosave`); Save stops rather than write over a scene or
material whose file's content changed on disk since it was opened or saved,
offering Overwrite, Reload or Save As, and writes a file deleted since again; an
agent's `scene_open` and `scene_save` reach the same scene document through the
editor bridge, refused with a reason where a person would be asked:
`engine_integration_editor_agent_scene`),
hierarchy (a drag onto a row, or onto empty space to unparent, keeps the entity
where it is in the world, as Unity's SetParent and Godot's reparent do, warning
when a parent's non-uniform scale shears it: `engine_unit_command_history`),
undoable commands, one action table (every shortcut's chord, menu label and
enabled test; chords match exactly, only undo/redo repeat, the entity edits act
only while the Scene view or the Entities panel was the panel last focused and
no asset's editor is in use since, Save writes the asset being edited while its
editor is in use and has unsaved changes, and otherwise the scene
(`engine_unit_editor_asset_editors`), a field being typed in keeps the keys that
type or edit its text, the entity edits do nothing until it is left, and any
other command, like closing the window, ends the typing first and so acts on
what was typed (`engine_unit_editor_typed_commands`), and
the Keyboard page of Edit > Preferences rebinds them, saved with the layout;
Preferences, on Ctrl+, by default, lists its pages, Appearance with the theme as
picture cards, Scene and Keyboard, down its left side, as macOS's System
Settings does, in the page layout Project Settings shares
(`editor_settings_pages.h`: `engine_unit_editor_preferences_panel`), the menu
bar's menus (`editor_main_menus.h`, their rows drawn by
`editor_facet_menus.h`), the Facet top bar
(`editor_chrome.h`: the engine's icon and menus, the play controls and simulation speed
centred, and on the right the Log's unseen problems, "Not saved" with its reason
on hover once a save was refused, and the open project's name, cut to the room
left, as Unreal's title bar shows it, the scene's name and unsaved mark heading
the Entities panel, then, while `editor.custom_frame` is on (the default on
Windows and Linux; Window Frame on Edit > Preferences' Appearance page), the
window's own minimize, maximize and
close, the bar being the window's title bar, moving it from every stretch
outside its menus and buttons, as the hub's slim bar does over the hub
(`editor_window_frame.h`); and the status bar along the bottom with the Log's
latest warning or error, cut to fit, which opens the Log when clicked, the
source being imported and how many follow it, or how many wait for Stop, the
play state, the simulation speed, the graphics API the renderer draws with, the
frame rate and, once this session has saved the scene, "Saved HH:MM" on the
computer's clock: `engine_unit_editor_chrome`,
`engine_unit_editor_scene_document`), the Scene view's overlays, floating on
glass over its image (`editor_scene_overlays.h`: Move, Rotate, Scale and the
handle axes in a rail at the top left; the 2D view toggle, the grid, snap and
its step, the fly speed and the stats overlay along the bottom left; the
selected entity's name and position at the bottom right; and the orientation
gizmo at the top right, `editor_orientation_gizmo.h`, the world's axes from the
camera's view, positive ends lettered, nearer over farther, an end clicked
turning the camera to look from that side, its centre and the Persp or Ortho
chip under it switching the projection, as Unity's centre cube and label do,
both hidden in a 2D view: `engine_unit_editor_orientation_gizmo`; in a view
too small for all of them the name gives way first, then the gizmo, then the
tools: `engine_unit_editor_scene_overlays`; an
orthographic view keeps the perspective view's scale at the target and orbits
on a right drag where a perspective one flies, and a 2D view, as Unity's 2D
mode, looks down -Z at the XY plane orthographically, its orbit drags panning
and its grid on that plane, giving back the 3D view it replaced when it ends
(`engine_unit_editor_camera`; `scene_view` reports and sets the mode,
`view.toggle_projection` on Keypad 5 and `view.toggle_2d` on 2 toggle it:
`engine_unit_editor_scene_view_commands`); a press on an overlay never picks,
marquees or flies), Facet's shared controls (`editor_facet_controls.h`: the
symbol button and capsule the bars are built from, the section header every
collapsible section uses, a chevron, the section's symbol and its label on a
row that fills only on hover, and the dashed button that adds to a list;
`editor_facet_properties.h`: the row of a label and its value every settings
and Inspector row is, the card a section's rows sit in and the switch a
yes-or-no row uses, a value never narrower than a word takes, its label above
it where both do not fit (`engine_unit_editor_property_rows`,
`engine_unit_editor_panel_widths`); `editor_facet_combos.h`: the drop-down
field, its choice cut to fit and a chevron at its end;
`editor_facet_menus.h`: the menu row that sets a symbol before its label;
`editor_facet_tooltip.h`: the wrapped tooltip; and `editor_number_field.h`:
the one number field, which scrubs when dragged and takes typing on a click;
`tools/check_duplicate_primitives.py` refuses a panel that calls ImGui for one
of its own: `engine_unit_editor_facet_controls`), the one look of the editor's
dialogs (`editor_dialog.h`: a heading beside a symbol, Enter pressing the main
button and Escape the one that changes nothing, in the middle of the window
whatever size it takes: `engine_unit_editor_dialog`) and the keyboard in an open
menu (`editor_menu_keys.h`: Escape, the arrows and Enter, as the system's menus
take them: `engine_unit_editor_menu_keys`), the Entities panel (a toolbar of a
search over entity names, which lists the matches flat until cleared, and the
"+" that opens the creation menu; the scene's name, with a dot while it has
unsaved changes, heading the rows, which scroll under it; each row the entity's
symbol and its label, the name or "Entity [n]" for one that has none, as every
place that names an entity shows it (`editor_entity_symbol.h`); the selection
an accent pill, brought into view with its parents opened when it was made
elsewhere: `engine_unit_editor_entity_menus`,
`engine_unit_editor_entities_panel`), the Facet theme
(`editor_theme.h`: dark and light token tables, an accent preference, and the
one table of status text tones every panel draws problems, warnings and live
state with; `editor.theme` and `editor.accent` repaint the style on the next
frame, as `editor.ui_scale` sizes it, and are kept in the layout file with the
other preferences: `editor_look.h`, `editor_preference_store.h`,
`engine_unit_editor_theme`, `engine_unit_editor_preference_store`), the
dockable panels as one table (`editor_panel_windows.h`: each one's window, its
symbol, the `editor.show_*` variable that opens it and its place in the default
layout, which Window's rows, Reset Layout and the stored preferences all read,
a panel that opens coming to the front with the focus; the layout file says
which UI scale its sizes are for, so at another, the next monitor's or a new
Interface Scale, its sides, windows and floating groups are sized to match
once, and get their own sizes back with the old scale even where they had to be
cut to fit: `engine_unit_editor_panel_windows`), docked
as cards on the canvas, a gap of it around and between them, the front tab's
label underlined, in the accent where its panel has the focus, and every
corner rounded, where ImGui's
dock space rounds only its outer ones, and a soft shadow under every window,
menu and dialog that floats over them (`editor_panel_frame.h`:
`engine_unit_editor_panel_frame`), Edit > Project Settings (the project's Lua
instruction and memory limits, checked against their range and against what the
running scripts already hold, its collision layer names and Unity-style
triangular Layer Collision Matrix (`editor_layer_matrix.h`:
`engine_unit_editor_layer_matrix`), and its largest save slot, its categories
listed down its left side under All, which shows each one under its own header
with its settings indented beneath, and one action row at its foot: Restore
Defaults for the categories shown, Revert and Apply for every change, the
changed categories saved into the `.project` document in one write and applied
at once (`engine_unit_editor_project_settings`); the Inspector's layer and mask
menus list the project's names), right-click menus on the two windows
that edit entities, as Unity's Hierarchy and Scene view have (on an entity: its
edits, Rename, Frame Selected, Create Empty Child and 3D Object Child; on empty
space: the creations, one table for every menu and the `create` command
(`editor_entity_creations.h`: Create Empty, the shapes, Camera, the lights, the
effects and Audio Source: `engine_unit_editor_entity_creations`), and Paste, a
Scene view creation landing
where the click meets the ground; the Entities panel's "+" opens that same
menu, as Unity's Hierarchy has its +, and neither the panel nor the Inspector
repeats a menu's edits as buttons; in the Scene view a right press that does
not move is the menu, one that drags flies), Rename in place on the row (F2;
Enter commits one undoable edit, Escape keeps the name), asset placement (a
prefab, cooked mesh or model dragged into the Scene view lands on the object
under the cursor or the ground, dropped on an Entities row becomes its child,
or double-clicked lands under the camera's focus, as Unity and Unreal place
dragged assets; one undoable step through the duplicate command, refused during
Play; a skinned mesh takes the lone controller in its folder that drives its
skeleton; `engine_unit_editor_asset_place`), asset index and content browser (a
toolbar of Back and Forward, the folder's path from Assets as buttons, a search
field, a type filter button, a grid-or-list view button, Refresh and the "+"
that opens Create; folders
and assets as a grid of tiles, each its thumbnail or type symbol on a rounded
square over its name, or as rows of symbol and name, a search result's folder
beside its row or on its tile's hover: `engine_unit_editor_assets_panel`; its
folder and type filter kept per project in the project's per-user data, the
folder stored below the asset root and reopened only while it is still a folder
there, so another project never opens at it
(`engine_unit_editor_content_browser_state`); sidecar files hidden, every
folder listed, an empty one included, a search that covers every folder, as
Unity's Project window does, a right-click menu on empty space and on a folder
with Create (a folder, a scene, a Lua script, a material, a Particle System or
a Post Profile, named in a prompt
first, as Godot's FileSystem dock asks, never over an existing name or a
leftover sidecar, and given its sidecar identity at once; `asset_create` for an
agent: `engine_unit_editor_asset_create`) and Refresh, an asset's own menu
offering only what can be done with it (`engine_unit_editor_asset_menus`), with
`l:<label>` terms keeping the assets an author labelled, and Find
Usages, which lists the scenes, prefabs, materials and animation controllers
naming an asset by its AssetRef, a sub-asset's included, or by its path), the
import of files copied, moved or changed in the project's asset folder by
another program (`editor_asset_refresh.h`: the editor looks on a project's first
frame and when its window gets the focus back, at the folder's signature before
any file, and never by itself while the scene plays; a change is taken in once
it has settled, or at once when an author asks:
`engine_integration_editor_asset_settle`; `editor_asset_imports.h`: each source
never cooked and each texture without a picture goes to the reimport queue while
that is idle, one at a time, and one that failed waits until a file its cook
could read, or a setting of it, changes, or an author asks; then each whose
files are not as its last import read or left them, by the numbers that
`editor_import_state.h` keeps between sessions, for the packer to tell whether
anything in them changed: `engine_integration_editor_asset_changes`,
`engine_unit_editor_import_state`; an asset that is
gone while documents use it is named once, when no import is left that could
make it again;
`editor_cook_output.h`: a cook writes to what its source was cooked to before,
and never over another source's; `asset_refresh` and `asset_import_status` for
an agent: `engine_integration_editor_asset_import`; what is copied together with
its `.meta` becomes an asset of its own, with a cook of its own:
`engine_integration_editor_asset_copies`; what is open, selected or
listed follows a file that moved, and a Save finds it even before the editor has
looked: `engine_integration_editor_outside_move`), the
Inspector's face for a selected asset or folder
(`editor_panels_asset_details.h`: its picture, name, type and path, a row of
what can be done with it, its import settings and contents, and its labels, kept
in its sidecar, as chips whose cross removes one:
`engine_unit_editor_asset_details`),
panels, the Scene view (orbit and flythrough editor camera, a flight past the
click slop, an orbit and a pan holding the mouse so the camera keeps turning at
the screen edge, the cursor put back where the drag began, and let go on
Escape, a lost focus or Play, click and marquee picking on the CPU, Frame
Selected, reference grid, a transform gizmo that writes only the channel it
moves, as Unity's tools do, so rotating a child of a non-uniformly scaled
parent never rewrites its scale (`engine_unit_editor_gizmo_step`), its handles
always along their positive axes, never flipped and hatched when the view turns
past one (`editor_transform_gizmo.h`: `engine_unit_editor_transform_gizmo`),
the selection's marks (`editor_scene_marks.h`: its collider's outline, its
lights' ranges and cones, an Audio Source's attenuation spheres,
`engine_unit_editor_audio_gizmo`, and its camera's frustum, from the end of its
spring arm if it has one, each on the object in the frame it is drawn in, as it
flies during Play and as it is dragged:
`engine_integration_editor_scene_marks`), light and camera icons sized by the UI
scale and an Icon Size preference and picked within what they draw, each the
Facet symbol its Entities row shows (`editor_symbols.h`: the editor's own icon
set as vector paths drawn through ImGui at any scale, and
`editor_entity_symbol.h`: a camera, a light, what an entity is made to be, a
mesh, an effect or a sound, a script, then a plain entity:
`engine_unit_editor_symbols`), and overlays, during play too; the move and
rotate handles on world or local axes) and the Game view (what the
highest-priority active Camera sees; with no Camera it is black, with a notice
and a Create Camera button, and a notice names two cameras that tie; game input
follows its focus; Take Screenshot, on F9, its toolbar button, the Edit menu
and the `screenshot` command, saves the view's own pixels as a PNG under the
project data directory's `Screenshots/`, one frame later so no menu, tooltip or
overlay is in it; a right-click on its toolbar row offers Take Screenshot, the
recording items and the Stats toggle, while its image, the game's, takes no
editor menu), Record Play and Replay (Edit menu, `demorec`, `demoplay` and
`demostop`; recordings under the project data directory's `Recordings/`, the
top bar showing REC or REPLAY), a stats overlay (the Scene view's Stats toggle)
and a Profiler window (Window > Profiler) graphing the last 300 frames, with the
CPU's scopes on each thread, their averages and the GPU's passes below
(`engine_unit_editor_profiler_panel`), both off by default, the Rendering window (Window > Rendering), each entry of the
renderer's settings table a property row on its section's card, a toggle a
switch, a slider a track and a value box and a choice a menu, one another
setting rules out greyed with what would bring it back
(`engine_unit_editor_rendering_panel`), the Log panel (the editor's log centre,
collapsing identical lines wherever they fall, as Unity's Console does, every
right-click in it offering Clear, Copy All and its Collapse, Autoscroll and
Pause toggles, each line its level's symbol, the time it was logged on the
computer's clock, its channel on a chip, its message, every message starting
on one line and cut to fit, and a count
chip for a repeat, an error's line tinted, its one toolbar row
(`editor_log_toolbar.h`) holding Clear, a
search field, the level filter as a segmented control showing each level's line
count, Collapse, Autoscroll and Pause as symbols and a filter button over the
channel and this-session filters, the filters moving to a second row in a
narrow panel and shrinking to symbols in one too short for that
(`engine_unit_editor_log_toolbar`), a line's menu adding its Copy
Message and navigation, with a command line under it that runs console
commands, whose output lands in the log, with history and Tab completion of
commands and cvar names), inspector metadata and drawers (the entity's symbol,
name, kind and an Advanced toggle across the top; a section only for each
component
the entity has, headed by the component's symbol; every field a property row,
its label, named as Unity names a field when no metadata names it, in a column
at the left that every row of the panel lines its value up behind, as wide as
the widest label up to half the row, so no label is cut short, and its value
filling the rest, or on the line under the label when the label or the value
does not fit beside the other, with no unit in the label, since the scene's
scale is the author's; a vector's or colour's components one joined field whose
segments open with their letters (X Y Z W, R G B, U V) in the axis colours, so
a component reads by its letter as well as its colour, a narrow field giving up
decimals and then its letters, never a digit, a colour's swatch before
them opening its picker (`editor_inspector_widgets.h`:
`engine_unit_editor_facet_controls`, `engine_unit_editor_property_rows`); a
reference to an entity, asset or file
its symbol and short name, the whole name on hover, "None" when empty, or what
an empty reference means where it means something, and "Missing" when it no
longer resolves (`engine_unit_editor_reference_look`); a Mesh section's
material as Unity's Inspector shows a renderer's, a mesh with no material
naming the Default Material it draws with, Physically Based with no textures,
and offering the mesh's own albedo, roughness, metallic and opacity, a
referenced material showing its own shader and texture slots, greyed, with Edit
Material... opening the material editor, and not the mesh's values, only its
fallback (`engine_unit_editor_mesh_material`); the material, Particle System
and Post Profile editors are asset documents of their own on one gate,
`editor_asset_document.h` (each its own history, which undo reaches while its
panel is the undo target, a reload from disk a step in it, the unsaved-change
prompt in front of closing or
switching it, and the disk check before a save), in one window
(`editor_panels_asset_document.h`: a bar of the file's name over its folder,
Reload from Disk and Save, over the fields, which scroll:
`engine_unit_editor_asset_editors`), which
`editor_asset_documents.h` lists for the quit and project-switch prompt; the
Particle System and Post Profile editors edit a plain value the runtime loads
and saves whole, and share its buffer, gesture bracketing and undo command
through `editor_value_document.h` (`engine_unit_editor_material_document`,
`engine_unit_editor_particle_document`,
`engine_unit_editor_post_profile_document`), with a heading over each category
only where a component's shown fields fall into two or more, a field that
matters only in one state of another shown only in it, as a camera's Field of
View in perspective and its Orthographic Size in orthographic, and one a
switch turns off greyed, saying on hover which
(`engine_unit_editor_inspector_rows`); a value typed in it lands on what it was
typed for however the selection changes meanwhile, the panel drawing that once
more before it turns to the new selection, whose fields have the same ids
(`editor_inspector_subject.h`: `engine_unit_editor_inspector_subject`); the
Script
section's behaviour list, each behaviour its script as a Source reference and
an Enabled switch, headed, when the entity runs more than one, by its script's
name and a menu with Move Up, Move Down and Remove Behaviour, as Unity heads
each MonoBehaviour, then Add Behaviour, whose menu lists the project's scripts
(`engine_unit_editor_script_behaviour_rows`), where add, remove and reorder are
each one undoable step that keeps every override with its script, and under
each the fields for the properties its script declares, each change an undoable
edit of the entity's overrides, an overridden value highlighted with Reset to
Default, a value the script no longer declares kept and listed with a button
that removes it: `engine_unit_editor_script_properties`,
`engine_unit_editor_item_lists`; the Inspector's Tags
row under the name shows an entity's tags as chips whose cross removes one,
before a field that adds one, each an undoable edit
(`engine_unit_editor_entity_tags`), a right-click on its empty space offers Add
Component, by
category, and Paste Component As New, enabled only while the component
clipboard holds a component the entity lacks; the Add Component button under
the sections opens a menu with the keyboard in its search, its entries under
their categories until a search lists the matches flat, the better match first,
Enter adding the top one and Escape closing it, as Unity's Add Component does:
`engine_unit_editor_add_component`), the component menu on each header's
options button (Reset, a one-slot component clipboard, Remove Component), a
Bake button on a Reflection Probe and one on a Nav Mesh Surface (which bakes
the editing World inside its box and writes its `.navmesh` file atomically,
named after the scene when it has no path yet and never over another file, with
a sidecar identity a rebake keeps: `engine_unit_editor_nav_mesh_bake`), the
entity clipboard (Copy, Paste, Paste As Child, built on the duplicate command),
material editor, live edit (a value changed during Play is transient; Apply to
Scene queues it for Stop to write as an undoable edit, and Cancel Apply or
Revert withdraws it: `engine_unit_editor_live_edit`; quitting or leaving the
project before that Stop asks about it as about any unsaved change:
`engine_unit_editor_quit_play`) and multi
edit, cameras, command history
(bounded by a 256 MiB byte budget, not a count, as Unreal's undo buffer is, so
any number of edits stays undoable until the commands held pass it; then the
oldest are dropped with one Warning, and a document whose dropped edits stay
applied never reads clean: `engine_unit_command_history`,
`engine_unit_command_history_token`).

### `samples/island/`

The sample game, a project of its own (`island.project`); its `assets/` is
mounted at `assets/`: scripts and scenes, meshes, the bundled prop pack,
sounds, starter templates. The editor opens it when started with no project
path.

### `engine_assets/`

The engine's own content, mounted at `engine/` and never part of a project:
shaders and their cook manifest, the editor fonts, the web shell, the bootstrap
mesh, and the template a new project is made from (`templates~/empty_project`,
a `~` folder the catalog never indexes, as Unity never imports one, so a new
project's copied identities are not the engine's too).

### `tools/`

Asset packer (one importer per cooked asset type behind
`tools/asset_packer/importer.h`, chosen by the type table's classification of
the source; the packer hashes, keys, skips an up-to-date cook and stamps what
the importer wrote; the outputs an author edits too, a model's materials and
prefab, go through one writer that replaces only what a cook wrote,
`tools/asset_packer/cooked_documents.h`, going by the mark each ends in
(`document_mark.h` in `content/`): `engine_unit_cooked_documents`,
`engine_unit_document_mark`,
`engine_integration_asset_packer_authored_documents`;
it is built beside the editor, whose Reimport, Move and
Rename run it as a child process, one at a time, rather than linking the
importers in: `engine_integration_editor_reimport`,
`engine_integration_editor_asset_move`; every run is given the shader compiler
built beside the packer in `shader_tools/` and the engine's shader sources,
which a surface is compiled with: `engine_integration_editor_surface_cook`,
decision [0030](decisions/0030-the-editor-imports-through-the-packer.md); it
compiles shader variants side by side, one for each hardware thread but one:
`engine_unit_shader_cook_parallel`),
`engine_validate` content checker (catalogues the
engine's, the project's and each package's content as bootstrap does, then
fails on any scene reference that resolves to nothing, and on any catalogued
prefab, material or animation controller whose own loader refuses it or whose
references resolve to nothing: `engine_validate_cli_names_dangling_asset_refs`,
`engine_validate_cli_names_dangling_document_refs`; with `--bake-navmesh` it
writes each scene's NavMeshSurface files through the editor's own bake path and
with `--check-navmesh` fails on a file that is missing or no longer what the
scene bakes: `engine_integration_engine_validate_navmesh`), the application
icon's writer (`tools/app_icon`, which the build runs to draw the engine's icon
into the `.ico`, `.icns` or `.png` that both windowed applications carry
on their platform: `engine_unit_app_icon`, `engine_unit_app_gui_target`),
binding generator, asset generators, the audit gates and their self-tests, CI helpers.

### `tests/`

Unit, integration, smoke (`gpu` label), benchmark, plus the shared harness.

What only a suite calls never ships. A helper that needs no more than a
module's own headers lives here, in `tests/`. One that reads private state,
counts a cost or makes a call fail is a **test hook**: declared in
`<module>/test_hooks/<component>_test_hooks.h`, defined in the component's
own source under `ENGINE_TEST_HOOKS`, and visible to that module's sources
and the suites alone (`engine_add_test_hooks` in
`cmake/EngineHelpers.cmake`). Only a build with the tests defines
`ENGINE_TEST_HOOKS`, so the player and the editor a user builds hold none of
it. Three forms cover what suites have needed:

- **Private state.** A class befriends `<Class>TestAccess` and nothing else;
  the hook header defines that type.
- **A counted cost.** A `core::TestCounter` (`core/include/engine/core/test_counter.h`)
  counts in a build with the tests and compiles to nothing in any other.
- **A fault to inject.** The product asks a function whether to fail now; in
  any other build the answer is a constant.

`tools/check_product_reach.py` holds the rule: a function that a header
outside `test_hooks/` declares and no product source calls is refused, unless
the baseline of older ones still lists it, and so is a hook no test uses. CI
links the player and the editor without the tests as well.

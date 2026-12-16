# 0016 — A project is the unit of authoring and shipping

**Date:** 2026-09-21. Owner decision, following the gap inventory that
produced [0015](0015-commercial-anime-engine-on-six-platforms.md).

**Status:** The main script point 1 lists is retired: a project has no
entry-point script, game code runs from scripts on entities, and a
document that still names one opens with a warning
(`engine_unit_project_document`). Point 5 is in place for a running game's per-user data: the
save slots and the rebound input map live in a per-project directory
(`core/include/engine/core/project_data.h`), named by the project's GUID
when it was opened from its document (`engine_unit_project_data_guid`)
and by its mounted content root otherwise. Point 1's document format
exists: the `.project` reader and writer
(`content/include/engine/content/project_document.h`) own identity, roots,
the scene list, the startup scene, the sandbox
budgets, the collision layers and their matrix, and the largest save
slot (all edited in the editor's Project Settings) and the packages it depends on (each mounted at `packages/<name>`, #759), and
`engine_unit_project_document` pins them. A project opens by path through
`engine::open_project` (`runtime/include/engine/project.h`,
`engine_integration_project_open`), which `engine_validate --project`
and the editor use.
Point 2 is in place with a prefix rather than a scheme: the engine's own
content (shaders, fonts, the web shell, the bootstrap mesh) lives in
`engine_assets/`, mounted at `engine/`, beside the project's content
mounted at `assets/` (`EngineConfig::engineRoot`); every authored path
was already spelled with the assets/ prefix and keyed by that spelling, so the
disjoint mounts cost no content migration.
`engine_integration_engine_mount` pins the refusal of a missing engine
root, and the engine finds its content through `ENGINE_ROOT` or beside its
executable, wherever it is started. The sample game is a project of its
own, `samples/island/` (`island.project`), which the editor opens by path
or, started with none, from beside the executable
(`engine_integration_project_open` opens it and checks its document is in
canonical form). The player is `engine_player` (`player/`), which links
`engine_runtime` and nothing from `editor/`; `tools/check_module_deps.py`
rejects an editor include or link there, and `engine_player_executable`
runs the real binary on the sample. The runtime half of the project hub
is in place: the engine runs with no project open, mounting only its own
content (`engine::configure_without_project`,
`engine_integration_bootstrap_without_project`); `engine::create_project`
makes a project from `engine_assets/templates~/empty_project/`, staged
beside its destination and moved into place whole
(`engine_integration_new_project`); and a run hands the next project, or
the hub, to its executable through `engine::request_project_switch`. The
editor started with no project is the hub (`editor/src/editor_project_hub.h`,
`engine_unit_editor_project_hub`): recent projects, Open, and New Project;
File > Open Project and Close Project return to it, and a project opens on
its startup scene (`engine_unit_editor_startup_scene`).

## Context

The engine has no notion of a project. `app/main.cpp` takes no arguments
and calls `bootstrap()` with defaults; `EngineConfig` is seven hard-coded
strings under `assets`; the editor can only be launched from the
repository root and cannot be told what to open. The sample game's scenes
and characters sit in the same `assets/` directory as the engine's own
shaders, fonts, templates and web shell, so deleting the sample deletes
the renderer's shaders. The editor is linked whole-archive into the only
executable, and nothing a game must own — its scene list, startup scene,
collision-layer matrix, audio bus graph, default input map, quality
tiers, tags, locales — has anywhere to live.

The primitives a project system needs already exist: the VFS mounts
several named prefixes, `platform_get_save_dir` resolves a per-user
directory by organisation and application, the JSON serializer carries
schema versions, and `engine_validate` opens scenes by path.

## Decision

1. **A project is a directory with a `.project` document at its root.**
   The document uses the same serializer, schema-version and
   refuse-on-malformed discipline as `.scene`
   ([0013](0013-malformed-authored-fields-refuse-the-load.md)). It owns
   the project's identity, its roots, its scene list and startup scene,
   its build targets, and every per-project table that today is
   hard-coded, missing or misplaced: collision layers and their matrix,
   audio buses, the default input map, quality tiers, tags and layers,
   locales, the main script and its sandbox budgets.
2. **Engine assets and project content are different mounts.**
   Engine-owned assets — shaders, built-in fonts, editor resources, the
   web shell — mount at `engine://`; the project's content mounts at
   `assets://`. The two never share a directory.
3. **The executables take a project path.** The editor opens a project,
   or its project hub when given none; the player runs one.
   `EngineConfig` is derived from the project document. Its hard-coded
   defaults survive only as the fixture for tests that run without a
   project.
4. **The editor and the player are separate executables.** The player
   links `engine_runtime` and nothing from `editor/`. A configuration
   that cannot build the player without the editor is a defect.
5. **State is split by owner.** Project state lives in the project
   directory and is meant to be committed. Per-user state — layout,
   recent projects, preferences — lives under `platform_get_save_dir`.
   Derived state — cooked outputs, thumbnails, caches — lives under a
   project-local cache root that version control ignores.
6. **The bundled sample is a project**, opened by path. It stays in the
   tree and stays runnable ([0004](0004-engine-first.md)); it stops being
   the engine's own directory layout.

## Consequences

- Every feature epic that needs a project-owned setting depends on this
  record; the project document is where those settings are reserved, one
  schema field at a time, rather than as scattered cvars.
- The six content-browser operations stubbed pending asset identity —
  rename, delete, move, duplicate, reimport, find dependencies — become
  project operations once identity and the project root both exist.
- The `assets` literals across content, runtime, renderer and core —
  sixty-five at the time of writing — are each a site this record
  obliges to resolve through a mount.
- Web shipping packages the project's `assets://` mount, not the engine
  tree.

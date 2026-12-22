# 0030 — The editor imports through the asset packer, as a child process

**Date:** 2026-12-20. Decided by the agent under the owner's standing
instruction to settle technical design from how established engines do
it (recorded on #1094).

**Status:** In force (#150). The contract is
`engine_integration_editor_reimport` and, for a surface,
`engine_integration_editor_surface_cook`.

## Context

The importers (glTF to mesh, skeleton, clips, the model prefab, the
texture thumbnail) live only in `tools/asset_packer`. The editor could edit
a source's import settings but could not apply them: an author had to run
the packer by hand. A Reimport needs one of two shapes:

1. **Link the importers into the editor.** One process, no start-up cost,
   but the editor would carry cgltf, stb and every future importer, and a
   crash or hang in an importer on a malformed file takes the editor and
   its unsaved scene with it. The rules also keep tools out of the
   editor's dependencies.
2. **Run the packer as a child process.** The command line, CI and the
   editor then cook through one importer, so a cook cannot differ by who
   started it, and a crash ends only the child.

Established engines take the second shape where isolation matters:
Unity's parallel import runs model and texture importers in Asset Import
Worker processes, and Unreal compiles shaders in ShaderCompileWorker
processes. Both keep the editor responsive and survive a worker's crash.

## Decision

- The editor cooks a source by running the asset packer as a child
  process through core's one process runner (`engine/core/process.h`),
  the end of its output captured, where the packer says why a cook
  failed. The packer is built beside the editor and found there the way
  the engine's content is (`core::find_app_content_file`), or where
  `ENGINE_ASSET_PACKER` names one.
- The shader compiler ships with the packer: `shader_tools/` beside it
  holds shaderc and the bgfx headers a shader includes, and the engine
  shaders a surface is compiled into are the ones the editor loads
  (#1612). Every run of the packer is given all three, so a reimport and
  a rename (decision 0031) cook a surface alike, and an author sets
  nothing up first. An engine built without shaderc refuses to cook a
  surface, naming the option that builds it. HARFANG's asset compiler
  finds its shader compiler the same way, in `toolchains/` beside itself,
  and O3DE's looks for DXC under `Builders/` beside its executable.
- The packer compiles a cook's shader variants side by side (#1610): one
  shaderc process for each hardware thread but one, which is left to
  whoever waits on the cook, and two at least. Unity compiles a build's
  shaders the same way, with compiler processes "generally one per CPU
  core in your machine" (its manual, Shader compilation). What a cook
  writes and reports does not depend on which compile ends first: each
  binary is its own compile's, and a failure is the first in order
  (`engine_unit_shader_cook_parallel`).
- One cook runs at a time, polled each frame, so the editor keeps
  drawing. A request for a source already waiting joins it, since that
  cook reads the settings as they are when it starts. A cook past ten
  minutes is ended and reported. Shutdown waits for a running cook rather
  than leave its outputs and stamp out of step, and a move waits for one
  rather than move files it is reading or writing; a cook still queued
  then follows its source and cooks it where it went.
- The cook writes the output the catalog records for the source, found
  by the source's identity and the local id the cook stamp gives
  `<stem><cooked suffix>`, else that name beside the source. A surface's
  is its cooked index, in `bgfx/cooked/` beside it, where the shader
  system loads its binaries from.
- The loaded mesh follows the cook through the stamp: the editor's
  hot-reload poll reloads a mesh in use whose `.cookstamp` changed, so a
  command-line cook reaches it the same way. A loaded surface follows
  through the shader system's poll of its binaries. A cook that fails
  leaves the previous output, and the staged reload keeps the previous
  mesh.
- An agent reaches it through `asset_reimport` and
  `asset_reimport_status` (decision 0027).

## Consequences

- Each cook pays a process start, which a single reimport does not
  notice; a bulk reimport of a project would, and is a reason to let the
  packer take several sources in one run, not to link it in.
- The catalog is built by the mount walk, so a cook from the editor
  catalogues its own outputs: when a reimport succeeds, the editor reads
  the cook's stamp into the catalog (`content::register_cook_outputs`),
  as Unity's asset database refresh takes in one changed asset rather
  than the project. A source cooked for the first time can be placed and
  referenced at once (#1600).
- The importers stay free to depend on what tools may, and the editor
  stays free of them.

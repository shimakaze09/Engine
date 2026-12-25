# Engine

An open-source C++23 game engine.

The repository is not production-complete yet. Game authors primarily work through Lua scripts and the editor. Engine contributors extend core systems in C++ under strict performance, safety, and correctness constraints.

The engine itself is the product: the bundled Island Hopper template and sample content are integration/test fixtures, not deliverables. Current work prioritizes engine robustness and foundations over template-driven features.

## Documentation map

Each fact has one home. Nothing mirrors anything else.

| Where | What |
| --- | --- |
| [`CLAUDE.md`](CLAUDE.md) | The contributor contract: the rules a change must satisfy |
| [`docs/architecture.md`](docs/architecture.md) | Invariants a change must preserve, and what each module owns |
| [`docs/vision.md`](docs/vision.md) | Product direction and priorities |
| [`docs/decisions/`](docs/decisions/) | One record per decision, with its date and rationale |
| [`.claude/skills/`](.claude/skills/) | Procedures: verifying a change, closing a finding, commenting, serialization, consolidating a primitive, stewarding a pull request |
| GitHub tracker | Open scope — findings, bugs, tech debt |
| The code | Current behavior |

## What this repository contains

- A runnable editor application, `engine_editor_app`, and a player, `engine_player`, that runs a game without the editor
- Runtime systems for ECS/world simulation, rendering, physics, audio, and scripting
- Lua 5.4 gameplay scripting bridge (`engine` Lua API)
- Generated Lua binding pipeline for annotated scripting accessors
- A sample game, `samples/island/`: a project of its own (`island.project` and its `assets/`)
- Test suites (unit, integration, smoke, benchmark, CMake configure-rejection) wired into CTest
- Asset tooling: `asset_packer` (mesh, skeleton and animation cook, shader cook, authored surface cook, metadata init) and the `engine_validate` content checker (`--project <dir>` catalogues the project as the engine does, checks every scene it lists, and loads every catalogued prefab, material and animation controller through its own loader; any reference that names no file or catalogued asset, a document that does not load, or a mount that does not index cleanly, fails it; `--bake-navmesh` writes each scene's navigation meshes, `--check-navmesh` fails on a stale one, and `--list-dependencies` prints every asset each scene needs, directly or through the documents it names)
- GitHub Actions CI under `.github/workflows/ci.yml`

## Core goals

- Keep the engine usable by non-programmers through scripting and editor-driven workflows
- Maintain predictable runtime behavior (no exceptions, no RTTI, explicit error paths)
- Keep module dependencies explicit and strictly downward

## Source commenting standard

Every tracked source, script, shader, build, and test file starts with a short file-level comment explaining its role. Public declarations in `include/` headers document purpose, ownership, failure behavior, and threading; private and self-evident declarations carry no comment.

The standard is in `.claude/skills/comment/`. `tools/check_source_comments.py` enforces file-level comment presence and `tools/check_comment_quality.py` rejects filler, misplaced doc comments, commented-out code, and untracked TODOs; both must report zero findings.

## What state the engine is in

There is no feature-status list in this repository, by decision
([0008](docs/decisions/0008-evidence-before-status.md)). Status labels
applied to code that nobody had run produced an inventory of features that
did not actually work — a post-processing stage that rendered every frame
and was never read, shadow types no producer could enable. So, instead:

- **The test suite is the inventory.** `ctest --test-dir build -N` lists
  every contract the engine currently holds itself to. That list, not a
  document, is what "works" means here.
- **Open scope lives on the GitHub tracker.** It is the only source of
  truth for what is broken, missing, or deferred.
- **On-screen renderer behavior is covered by CI only in software.** The
  Linux Release lane draws the `gpu` suites on Mesa's software Vulkan
  (lavapipe), and four of its frames are held against stored references
  (`engine_integration_golden_frames_gpu`: shading models, a shadow, the
  sky, a skinned toon character); the other suites assert regions of their frames. The web lane draws
  frames in headless Chromium on SwiftShader's WebGL2 and fails on a page,
  engine or WebGL error, but compares no image. Only the Windows, Linux and
  macOS Release lanes cook shaders; every other lane builds with the cook
  off. No lane draws on a hardware GPU, so a rendering feature is only as
  verified as the last time somebody ran the editor and looked at it.

The engine builds, runs an editor, simulates a deterministic world, and
plays the bundled template. It is not production-complete.

## Tech stack

- Language: C++23
- Build: CMake 3.28+
- Window/input: SDL3
- Rendering: bgfx (Vulkan is the proven backend; D3D11, D3D12 and Metal
  are selectable but unproven; WebGL2 runs the shipped page error-free in
  CI (`engine_web_page_boots`) with no image check, so its shadows have
  not been observed in a browser; shaderc-cooked `.sc` shaders)
- UI/editor: ImGui + ImGuizmo
- Scripting: Lua 5.4 (C API)
- Audio: miniaudio (WAV, Ogg Vorbis through the stb_vorbis decoder in the
  same miniaudio checkout, MP3, FLAC)

Every third-party dependency is fetched through CMake `FetchContent` at a
pinned commit; only SDL3 is looked up locally first.

## Repository layout

- `app/`: the editor's entry point (`engine_editor_app`)
- `player/`: the player's entry point (`engine_player`), which links no editor code
- `core/`: platform, input, job system, logging, reflection base, VFS
- `math/`: math primitives and transforms
- `content/`: asset catalog, identity and `.meta` sidecars, cook-stamp staleness checks, streaming
- `physics/`: simulation and collision stepping
- `navigation/`: the navigation mesh bake and path queries
- `renderer/`: mesh, texture, shader, command buffer, bgfx backend
- `audio/`: runtime audio services
- `scripting/`: Lua runtime and engine bindings
- `runtime/`: engine bootstrap/run loop, world/ECS, scene and prefab serialization
- `editor/`: editor integration, camera, command history
- `samples/island/`: the sample game, a project of its own: `island.project` and the scripts, scenes and content under its `assets/`, mounted at `assets/`
- `engine_assets/`: the engine's own content (shaders and their cook manifest, editor fonts, the web shell, the bootstrap mesh), mounted at `engine/`
- `tests/`: unit, integration, smoke, benchmark, and CMake configure-rejection tests
- `tools/`: asset packer (glTF/GLB → `.mesh`, shader-manifest cook, `--init-meta`, `--move`), `engine_validate` content checker, the application icon's writer, Lua binding generator, content generators, audit gates and their self-tests, CI helpers
- `docs/`: architecture invariants, product vision, decision records
- `.claude/skills/`: the procedures agents and contributors follow
- `.github/workflows/`: CI definitions

## Build prerequisites

- CMake 3.28+ and Ninja
- Python 3 (required for generated Lua bindings during configure/build)
- A C++23-capable compiler (see the toolchain policy below)

### Compiler support policy

The engine centers on one canonical LLVM toolchain per platform, with two
secondary compilers validated for portability:

- **Tier 1 — canonical (used for development and primary CI)**
	- Windows x64: the `clang-cl` that ships with Visual Studio (its "C++
	  Clang Compiler for Windows" component). Visual Studio's STL accepts
	  only that Clang release, so a separately installed LLVM earlier on
	  `PATH` fails with `STL1000`; the presets name Visual Studio's own
	  copy. Executables embed a UTF-8 active-code-page manifest
	  (`cmake/windows_utf8.manifest`), so running them needs Windows 10
	  version 1903 or newer
	- Linux x64: `clang++` 19 or newer (clang 18 cannot compile libstdc++'s `<expected>`)
	- macOS: AppleClang 16 (Xcode 16) or newer. macOS is an editor platform by
	  [decision 0015](docs/decisions/0015-commercial-anime-engine-on-six-platforms.md)
	  and cooks the `metal` shader profile; CI runs Metal regressions on the
	  runner's paravirtual GPU, and the live editor on a Mac rests on a human
	  observation
- **Tier 2 — portability validation (dedicated CI compatibility lanes)**
	- Windows x64: MSVC
	- Linux x64: GCC

Engine code stays standard C++23 with no compiler-specific language
extensions; Tier 2 exists to prove that, not to relax it. The
`CMakePresets.json` presets encode the canonical flows and are the
recommended way to configure.

Notes:

- SDL3 is discovered with `find_package(SDL3 CONFIG QUIET)` first, then fetched from source if unavailable.
- First configure/build may need internet access due to dependency fetches.

## Quick start

From repository root, configure with the preset for your platform
(`windows-clang-cl-debug`, `linux-clang-debug` or `macos-clang-debug`, or
`-release` for an optimised build), then build. These presets build the
engine, the editor and the tools only.

On Windows, run from a Visual Studio Developer PowerShell: the preset is
Ninja + clang-cl, which needs the MSVC environment.

```powershell
cmake --preset windows-clang-cl-debug
cmake --build build --parallel
```

```bash
cmake --preset linux-clang-debug
# macOS (Xcode 16 or newer, which shaderc needs):
# cmake --preset macos-clang-debug
cmake --build build --parallel
```

### Contributing: building and running the tests

The test suites are opt-in, as SDL3's `SDL_TESTS` and Godot's `tests=no`
default: a user building the engine does not compile them. Contributors
configure with the `-dev` preset (Debug plus tests), which uses the same
`build/` directory (`-bench` is Release plus tests, for the benchmarks, in
`build-release/`):

```bash
cmake --preset linux-clang-dev      # or windows-clang-cl-dev, macos-clang-dev
cmake --build build --parallel
ctest --preset linux-clang-dev-headless   # every suite but the gpu-labelled ones
```

A test preset run against a build without tests fails rather than passing
empty. `ENGINE_BUILD_TESTS=ON` on any other configure does the same as a
`-dev` preset.

`cmake --list-presets=all` shows every configure/build/test preset
available on the host, including the GCC flows and the ASAN+UBSAN presets.
A generic `cmake -S . -B build` with the environment-default compiler may
work but is not a supported configuration. CI configures the canonical
toolchains with flags equivalent to the presets (it does not invoke them),
plus the MSVC/GCC compatibility lanes.

### Build options

| Option | Default | Effect |
| --- | --- | --- |
| `ENGINE_TARGET_PLATFORM` | host | `Win64`, `Linux`, `macOS` (headless tests only for now), `Web` (Emscripten plus `ENGINE_WEB_COOKED_DIR`); `Android` and `iOS` are rejected at configure |
| `ENGINE_RENDERER_BACKEND` | `bgfx` | The only accepted value; the variable survives so existing `-D` invocations keep working (see [decision 0001](docs/decisions/0001-bgfx-as-the-rhi.md)) |
| `ENGINE_BGFX_SHADERC` | `ON` | Builds `shaderc`, which the editor cooks a project's surfaces with, and cooks the shader manifest. Lanes that never consume cooked binaries turn it off, and the cooked test sections skip. Needs `ENGINE_BUILD_TOOLS=ON`; forced off for Web |
| `ENGINE_MAX_ENTITIES` | `65536` | ECS fixed capacity |
| `ENGINE_DETERMINISTIC_FLOATS` | `ON` | `/fp:strict` / `-ffp-contract=off` |
| `ENGINE_SANITIZERS` | `OFF` | ASAN + UBSAN (GCC/Clang; ignored on MSVC). TSAN has no option: CI passes `-fsanitize=thread` through `CMAKE_CXX_FLAGS` |
| `ENGINE_BUILD_TESTS` | `OFF` | The CTest suites, for contributors; the `-dev` and `-bench` presets and CI turn it on |
| `ENGINE_BUILD_TOOLS` | `ON` | `asset_packer`, `engine_validate` and the shader cook |

Sanitizer flags are declared before the first `FetchContent_MakeAvailable`,
so they instrument bgfx and SDL3 as well as the engine's own targets;
`add_compile_options` applies only to targets created after it. The
determinism flags are declared after those two fetches: they cover the
engine and the Lua VM, which the simulation depends on, and not bgfx or
SDL3. The per-target warning and conformance flags are applied by
`engine_apply_strict_compile_options` in `cmake/EngineHelpers.cmake`, so
third-party `FetchContent` targets never inherit those.

On Linux, bgfx's CMake requires the OpenGL and X11/Wayland development
headers; the package set CI passes to
`.github/scripts/install-linux-deps.sh` is listed in
`.github/workflows/ci.yml`.

Run the app after build:

- Windows: `build\engine_editor_app.exe`, a windowed application that opens
  no console window; started from a terminal, it prints there.
- Linux: `./build/engine_editor_app`, or open `build/engine_editor_app.desktop`
  from a file manager or launcher, which runs it without a terminal.
- macOS builds it as `build/engine_editor_app.app`, a bundle Finder launches
  without Terminal. The bundle finds the engine content and the sample the
  build copies beside it (`engine_player_executable` runs the player bundle
  that way); the editor on Metal still awaits a Mac observation (#672).

Both applications carry the engine's icon where their platform looks for
one: in the `.exe`, in the bundle, and in the desktop entry
(`engine_unit_app_gui_target`).

The editor opens the project named on its command line, either the
project's directory or its `.project` file (`engine_editor_app
path/to/my_game`), on its startup scene. Started with none, as from a file
manager, it shows the project hub, as Unity Hub and Godot's project manager
do:
- the projects opened recently (the first start lists the sample the build
  copies beside it, `build/samples/island`), each with when it was last
  opened: click one to open it, or search them by name or location. One no
  longer found (moved, deleted, or on a drive that is not connected) stays
  listed as Missing until you choose Remove from List in its "..." menu, as
  Unity Hub and Godot's project manager keep one
  (`engine_unit_editor_project_hub`, `engine_unit_editor_recent_projects`);
- **Open...** picks a `.project` file;
- **New Project** makes one from the empty 3D template (a camera and a
  light, as Unity's 3D template holds, and no script), under the name and in
  the folder you give it, and opens it;
- **Samples** opens the sample that comes with the editor.

The hub loads only what it shows, so it starts quickly: it opens no audio
device, and its frames are its UI over a cleared window, the renderer
making none of the programs, targets, shadow maps or environment bakes a
world needs (`engine_integration_hub_draws_no_world_gpu`).

A project opens behind a splash, as Unity's and Unreal's editors open
theirs: a small window naming the project, the stage the load has reached
(starting audio, indexing assets, loading materials, opening the scene) and
a bar of how far it has come. Once the editor has drawn its first frames
the splash closes and the main window appears at its stored size, or on a
first launch at its default size with the default panels laid out in it
(`engine_integration_project_loading_screen`). The hub opens without one.

File > Open Project... and File > Close Project leave the open project for
another or for the hub, asking about unsaved changes first. A project named
on the command line that cannot be opened says why in an error box. One
that File > Open Project or the hub cannot open leaves the current one as
it is and says why: the path, the reason and its detail (the document's own
complaint, the missing file, or the engine version that saved it), in the
hub or, with a project open, in a "Could not open project" window
(`engine_unit_editor_project_hub`, `engine_integration_project_open`).

Save never writes over a scene, material, Particle System or Post Profile
whose file changed on disk after the editor opened or last saved it (a
teammate's pull, another tool). It stops with the file untouched and offers
Overwrite, Reload or Save As (an asset: Overwrite or Reload from Disk), as
Unity and Godot ask about an asset changed outside the editor. A file deleted
in the meantime is simply written again. Reloading an asset is an edit like
any other: Undo brings back the unsaved changes it replaced
(`engine_unit_editor_scene_document`, `engine_unit_editor_material_document`,
`engine_unit_editor_material_edit`, `engine_unit_editor_particle_document`,
`engine_unit_editor_post_profile_document`).

File > New Scene starts an empty scene. File > New Scene from Template, as
Unity's New Scene dialog does, offers Basic (a camera and a light: the
scene a new project starts with) and every scene saved in the project's
`templates/` folder under its content root. The chosen scene opens
untitled with nothing unsaved, so Save asks where to put it and the
template itself is never written (`engine_unit_editor_scene_document`).

`engine_player` runs a game without the editor, as a Unity player build or a
Godot export does: `engine_player path/to/my_game` (the sample beside it
with none) opens a window titled with the project's name and plays its
startup scene, loaded before the first frame so its scripts begin play
once, as Unity and Unreal load the first scene before any gameplay code
runs. The window stays black, and the game silent and unstepped, until that
scene can show whole: its scripts have begun play, its meshes have loaded, its
light probes are captured and the graphics driver has compiled what it draws
with (`engine_integration_player_first_frame_gpu`). The `app.startup_hold`
cvar, which the environment sets as `ENGINE_CVAR_app_startup_hold`, is the most
seconds this may take, 10 by default; after that the scene shows as it is and
the log warns of what is missing. At 0 it shows at once.
`--headless` runs the game without a window, and `--max-frames N` stops it
after N frames, not counting those behind the black window. It exits 0 when
the game quits, 1 when the project
cannot be opened or an option is wrong (the reason is printed, and shown in
a box when windowed and attended), and 3 when the startup scene does not
load (`engine_player_executable` runs the real binary through each case). On
the web, `engine_player.html` is the page a game is shared as, and
`engine_editor_app.html` is the editor. `engine_editor_app --max-frames N
path/to/my_game` opens the editor on a project and closes it after N frames,
which CI uses to check that the editor built alone carries its content.

A run is unattended when nobody is there to answer a dialog: CI, a test, a
server or an AI agent driving the engine. `--headless` and `--max-frames`
make a run unattended, as does the `ENGINE_UNATTENDED` environment variable
set to anything but `0`. An unattended run never opens an error box, even on
a fatal error; it prints the reason and exits with its code
(`engine_unit_platform_unattended`).

Each windowed run writes its log to `logs/editor.log` under the per-user data
directory (`logs/player.log` for `engine_player`), keeping the previous run's as
`editor-prev.log`, as Unity keeps `Editor.log`; a failed start shows an error
box naming it. With `ENGINE_LOG_FORMAT=json` the terminal and the log file
get one JSON object per line instead (`time`, `level`, `channel`, `message`,
`frame`, `thread`), for an agent or a CI step to parse rather than match
prose (`engine_unit_logging_json`); an unknown value keeps text and says so.
The editor's own Log panel holds what a game's author needs: script
output, warnings and errors, and the replies of the commands run there, as
Unity's Console does. The engine's own bookkeeping (what started, what
it counted, a swapchain reset) is logged at Trace, which reaches the
terminal and the log file but never the panel, and a running frame logs
nothing at all (`engine_unit_editor_console_capture`,
`engine_integration_quiet_frames`). The panel's
command line runs console commands (`help` lists them, `get` and `set` read and
write cvars; Tab completes, Up and Down recall), as Unreal's Output Log does. A
quoted value is one argument, and a text cvar takes the rest of the line, so
`set r_fog_color 0.2 0.3 0.4` sets all three numbers; a line that is too long
or has an unclosed quote is refused with a message rather than run in part.
Each command declares its arguments (name, type, whether required, range)
and its result. `help` prints each command's usage, and arguments that do
not fit are refused with that usage before the command runs. An agent reads
the same declarations (`console_get_specs`) and gets a typed result back
(`console_execute` with a `ConsoleResult`, so `get` returns the cvar's
value as a bool, integer, number or string: `engine_unit_console_command_specs`).

The per-user data directory also keeps, in `pipelines/`, what the graphics
driver compiled each pipeline into on Vulkan and Direct3D 12, one file for
each API and GPU, so that the next run is handed it and does not compile it
again (`engine_integration_pipeline_cache_gpu`). A new driver version starts
the file anew, and deleting it costs one run the compiling. The console's
`pipeline_compiles` says how many pipelines this run compiled and how many it
reused; the `r_pipeline_cache` cvar at 0 turns the keeping off.

What no run has kept yet compiles before it is needed: the engine draws each
kind of thing a scene holds once, off screen, soon after its mesh has loaded,
so the first look at it does not hold a frame up
(`engine_integration_pipeline_warmup_gpu`); a player's first scene waits for
all of them behind its black window. The console's `pipeline_warmup`
says how many kinds are ready and how many still wait; the `r_pipeline_warmup`
cvar at 0 turns it off.

To see what a frame spends its time on, open Window > Profiler. Its CPU
section draws the last frame thread by thread, the main thread and each worker
with the jobs it ran, and lists what every stage, job and step inside them
took on average over 30 frames; its GPU section lists the whole frame and then
each pass of each view (`game: bloom`, `scene: tonemap`) the same way
(`engine_unit_editor_profiler_panel`). The console's `cpu_times`
(`engine_integration_pipeline_cpu_times`) and `gpu_times` print those averages
and return the frame's milliseconds, for an agent or a player with no editor.
The CPU is always timed; the GPU's passes are only while the Profiler is open
or after `set r_gpu_times true`, because timing them costs a little too.
Vulkan and Direct3D time every pass
(`engine_integration_gpu_pass_times_gpu`); a device that cannot, as on Metal,
says so instead of listing zeros. `gpu_memory` adds the memory the driver says
is in use to the engine's own count.

An agent harness (Claude Code, Codex, Cursor) drives the player through
the Model Context Protocol: `engine_player --mcp --headless my_game`
answers MCP requests on standard input, one JSON-RPC message per line, and
writes each response as one line on standard output, with log lines on
standard error. Each described console command is a tool whose input and
output schemas come from its declaration; a call runs between frames, one
at a time and none before the first scene shows, and returns what the command
printed and its typed result, or the reason it failed. The player stops when
the harness closes its input (`engine_unit_mcp_protocol`, and
`engine_player_mcp_stdio` through the real binary). A harness config names the
binary and those arguments as the server's command.
`--mcp-port <port>` on the player or the editor also
serves MCP on that loopback port while it runs (0 picks a free one, named
in the log and in `mcp-port` in the per-user data directory), one client
at a time; a client that leaves ends only its connection, and the editor
keeps the port across project switches (`engine_unit_mcp_socket`,
`engine_player_mcp_port`).

`engine_mcp`, built beside the player, is the server command a harness
config names. It reads that port file and relays the harness's stdio to the
running editor or player; when none is running it starts
`engine_player --mcp --headless` in its place, with the project given as
its argument. `--port` names a port instead, and a call that gets no answer
within `--call-timeout` seconds (120 by default) gets an error so the
harness is never left waiting. `quit` ends a player; the editor refuses it,
since it closes through its own unsaved-changes check
(`engine_mcp_relay`, and `engine_mcp_relay_editor` against the editor).

Under `--mcp` the simulation starts held, so nothing advances until the
agent says so and no result depends on how fast the harness is. `step`
runs N fixed steps, one a frame, with the keys it names held down through
the same input path a keyboard uses, and the agent's next call waits until
they have run. `pause` holds the simulation or lets it play on the clock
again, and `hash` returns `World::state_hash`. The same calls give the
same hash on every run: `engine_player_mcp_coin_run` plays the coin run
this way twice, collects every coin both times, and gets one hash.
`log_mark` marks the log and `log_since` returns the lines logged after
the mark, with their level and channel, and says how many a long gap
dropped (`engine_unit_log_journal`). At tick 0 of a held run, `record
path.demo` records the steps' input and state-hash checkpoints until
`record_stop`; `replay path.demo` in a fresh run feeds that input back as
it steps, and `replay_report` says how many checkpoints matched and the
first tick and hash section that did not. The coin run test records the
route and replays it with plain steps to the same hash. The sample's
player reads its keys once a frame, which a recording cannot reproduce
(#1333), so that test plays a copy reading them once a step. `capture
frame.png` saves the next presented frame and holds the next call until
it is written, and `capture_report` says whether it was; a headless player
has no rendering device and refuses it (`engine_player_mcp_capture_gpu`
runs it in a window). `pointer_click`, `pointer_move`, `pointer_drag` and
`pointer_scroll` act at a pixel of that picture: `pointer_click 120 48
right` right-clicks there, and a count of 2 after the button
double-clicks. They reach the engine as a mouse's events do, one step a
frame, and leave the mouse itself where it is; the next call waits until
the window has had the frames to answer (`engine_unit_agent_pointer`).
`key_press ESCAPE` or `key_press LCTRL S` presses keys in the window, and
`key_type` types text into the field that has the keyboard, whether or not
the window is in front (`engine_unit_agent_keyboard`).

An agent edits the running World in the scene file's own JSON, naming each
entity by the persistent id a saved scene keeps. `entities` lists them,
`entity_get` prints one as a scene file writes it, and `entity_create`,
`entity_set` and `entity_delete` change them: `entity_set` decodes every
component it is given before it sets any, and refuses the whole object
over one bad key or value. `scene_save assets/<name>.scene` writes the
World, and `scene_open` loads a scene in its place, the next call waiting
until it has. `engine_player_mcp_scene` builds two entities, saves them,
deletes one, reopens the file and reads both back unchanged. The whole
loop, edit then play then check then repeat, works in one session:
`engine_player_mcp_agent_loop` creates a falling body, saves the scene and
steps it, then reopens the scene and steps again to the same position and
hash, then moves the body higher and steps to a different hash with the
body higher than before. Attached to
an editor that is not in Play, each `entity_create`, `entity_set` and
`entity_delete` is one step in the editor's undo history: Undo restores the
entities exactly, a deleted parent's children included, and the scene
reads as modified until it is saved (`engine_unit_editor_agent_edits`).
There `scene_open` and `scene_save` act on the scene open in the editor, as
File > Open and File > Save As do, so the next Save writes the file of the
scene the agent opened or saved. `scene_open` refuses to drop unsaved
changes unless its `discard` argument is `true`. In Play the World is the
game's: `scene_save` is refused, and the scene `scene_open` loads lasts
until Stop brings the authored one back; while Play is paused `scene_open`
is refused too, since nothing loads until Play resumes
(`engine_integration_editor_agent_scene`, and `engine_editor_mcp_scene`
through the relay).
In the editor, `select 2 3` selects those entities, the last as the primary,
refusing the whole list over one id no entity has, `select` alone clears the
selection, and `selection` lists it by id and name
(`engine_unit_editor_selection_commands`).

The editor's menus are also reachable as commands
(`engine_unit_editor_action_commands`):

- `create cube` makes what Entity > 3D Object > Cube makes: a mesh, a
  collider and a name, at the Scene camera's focus, selected, as one undo
  step. It returns the new entity's id. `create` takes everything that menu
  makes by its name there: `empty`, the other shapes, `camera`, a light such
  as `point_light`, an effect such as `particle_emitter` or `fog`, and
  `audio_source` (`engine_unit_editor_entity_creations`).
- `action edit.undo` runs an action by the stable id its row has in the
  action table, as the menu item does. `actions` lists the ids and whether
  each can run now.
- An action that would wait on a person is refused, and the refusal names
  the command an agent runs instead where there is one: Open Scene and
  Save As (`scene_open`, `scene_save`), Rename (`entity_set`), a Save
  with no file yet, and New Scene over unsaved changes. Exit is refused
  too, as `quit` is in the editor.
- `action file.save` writes what Ctrl+S writes: the asset being edited while
  its editor is in use and has unsaved changes, and otherwise the scene
  (`engine_unit_editor_asset_editors`). It fails with the reason when it
  wrote nothing, because the file changed outside the editor or cannot be
  written (`engine_integration_editor_agent_scene`).
`scenes`
lists the scenes the project's document names, in its order, the startup
scene marked `(startup)` (`engine_player_mcp_scenes`).

If the editor has to close on an internal error or a graphics-device failure
(a driver reset, a lost GPU), it first saves the unsaved scene to `Recovery/`
in the project's per-user data directory, as Unity keeps a `_Recovery`
folder, and the error box names the file. During Play the copy is the scene
as it was before Play. A device failure exits with code 4
(`engine_integration_fatal_recovery`,
`engine_integration_fatal_device_recovery`).

While a scene has unsaved changes the editor also copies it every five minutes
to `Autosave/` in the same directory, never over the scene's file, as Unreal
autosaves; Edit > Preferences > Scene sets the interval, or 0 for off. When
the editor next opens a project after a crash, a kill or a fatal error, it
offers the last copy before the startup scene loads: **Recover** opens it as
the scene, unsaved, so Save replaces the file; **Inspect** opens it untitled;
**Discard** opens the project as usual (`engine_unit_editor_autosave`).

The editor's look is Facet: a dark or a light theme and an accent colour
(Iris, Ocean, Jade or Ember), chosen under Edit > Preferences > Appearance, with
`set editor.theme light` and `set editor.accent jade` at the console. The
change applies on the next frame and is kept with the layout
(`engine_unit_editor_theme`). Interface Scale on the same page, or `set
editor.ui_scale 1.25`, sizes the text, the controls and the panels over the
scale the display is set to (`engine_unit_editor_panel_windows`).

F9, the Game view's Screenshot button, Edit > Take Screenshot or the
`screenshot` console command saves what the Game view shows as a PNG under
`Screenshots/` in the project's per-user data directory, as Unreal's F9 saves
into `Saved/Screenshots`; the Log names the file. A Game view tab behind
another comes to the front first, and nothing the editor draws over the view
is in the picture.

Edit > Record Play (or `demorec [name]` in the Log) enters Play and records the
session, as Unreal's `demorec` does; Stop saves it under `Recordings/` in the
project's per-user data directory. Edit > Replay Latest Recording, the Replay
submenu or `demoplay [name]` enters Play again with the recorded input in place
of the live devices, from the same scene, and the Log reports whether the
replay reproduced the recording (the world's state hash at every tick both runs
observed) or the first tick and state (transforms, rigid bodies, random...) that
differ. `demostop` stops either. The toolbar shows REC or REPLAY meanwhile.

A model's cooked parts fold under its tile, as Unity's Project window shows a
model's meshes and clips under the model: the meshes, skeleton and clips its
cook stamp names, and a file the cook read that has no sidecar of its own (a
glTF's `.bin`), are not tiles of their own until the expander at the model's
right edge opens it. The model shows its cooked mesh's thumbnail. It is the
cook's record that ties them, never the file names; a search or a type filter
lists the parts flat, and a mesh's cooked collision hull is hidden
(`engine_unit_editor_assets_panel`).

Create, on a right-click in the Assets panel or on the "+" of its toolbar,
makes a folder, a scene, a Lua script, a material, a Particle System or a Post
Profile in the folder shown, asking for its name first; `asset_create
particle_system assets/effects/fire` makes the same for an agent and returns
the new asset's path (`engine_unit_editor_asset_create`,
`engine_unit_editor_asset_menus`).

Selecting an asset or folder in the Assets panel makes it the selection, as
in Unity: the entity selection clears and the Inspector shows the asset, with
its name, type and project path, what can be done with it (Open, Place in
Scene, Preview for a sound, Reimport), its Import Settings, a model's Contents
and its Labels; selecting an entity clears it again
(`engine_unit_editor_assets_panel`, `engine_unit_editor_asset_details`).
Assets can be labelled, as Unity's Asset Labels are: type a label into the
Inspector's Labels section and press Enter; the cross on a label removes it. A
cooked output keeps no labels of its own, so it has no Labels section.
Labels are kept in the asset's `.meta` sidecar, so they are committed with the
project, and `l:<label>` in the Assets search keeps the assets carrying it
(`l:env rock` also needs "rock" in the name).

The island sample starts on an empty 3D scene, as a new Unity project does: a
Main Camera and a Directional Light, and no script. A project has no entry-point
script; game code runs from scripts attached to entities, as Unity's
MonoBehaviours do. The player boots
`assets/main.scene`, the same scene; `engine_integration_startup_template`
keeps the two identical. File > New Scene from Template lists the Island
Hopper template (`assets/templates/island_hopper.scene`), and File > Open
Scene... opens the sample scenes
(`assets/samples/playground.scene`, `assets/coin_run.scene`,
`assets/shading_models.scene`).

Measure the engine's speed with the benchmarks, in a Release build with tests
(the `-bench` preset). `engine_bench_frame` times the whole CPU frame with
1,000 and 10,000 meshes, moving parts and physics bodies, and with 25 and 250
animated characters, prints what each step of it took, and times a scene's save
and load:

```powershell
cmake --build build-release --target engine_benchmarks
ctest --test-dir build-release -R engine_bench_frame --verbose
```

CI runs them all and holds their ratios, not their milliseconds, to
`tests/benchmark/perf_baseline.json` (`tools/ci/run_perf_gate.py`).

## Running tests

Run all tests:

```powershell
ctest --test-dir build --output-on-failure
```

Run a subset by name pattern:

```powershell
ctest --test-dir build --output-on-failure -R engine_unit_
ctest --test-dir build --output-on-failure -R engine_integration_
ctest --test-dir build --output-on-failure -R engine_smoke
ctest --test-dir build --output-on-failure -R engine_bench_
```

The suite includes targets such as:

- `engine_unit_foundation`
- `engine_unit_math`
- `engine_unit_runtime_world`
- `engine_integration_ecs`
- `engine_integration_vertical_slice`
- `engine_integration_determinism`
- `engine_integration_thread_count_determinism`
- `engine_integration_coroutine`
- `engine_integration_timer`
- `engine_smoke`
- `engine_bench_frame`
- `engine_bench_physics_perf`

Some tests are labeled `gpu`: they open a device and draw. CI runs them on
the Linux Release lane, on Mesa's software Vulkan (lavapipe) under Xvfb, and
on Windows lanes of their own, on WARP (Microsoft's software rasterizer)
through D3D11 and through D3D12; every other lane excludes the label. The
`r_bgfx_software_adapter` cvar (set it with
`ENGINE_CVAR_r_bgfx_software_adapter=1`) asks for that software adapter on
any machine.

Tests labeled `window` need a real window but no device, such as the
cursor modes against SDL's own window state
(`engine_unit_platform_cursor_window`). The Windows and macOS lanes run them
in their ordinary test step, which has a desktop. On Linux they skip, with
the reason printed, where there is no X or Wayland display, and the Linux
Release lane runs them under Xvfb with the `gpu` suites.

## Continuous integration

GitHub Actions configuration lives in `.github/workflows/ci.yml` and currently
runs twelve jobs. Every job except the cross-platform determinism comparison
and the web lane starts at once; engine targets build with warnings as
errors on every lane, and CTest runs four tests at a time. Each native lane
restores its built dependencies from a cache that only pushes to `main`
save, one entry per OS and configuration:

- Windows, Linux, and macOS builds in Debug and Release on the canonical
  toolchains (`clang-cl` via Ninja, `clang++-19`, AppleClang),
  with headless-safe CTest filtering; the Linux Release lane also runs the
  `gpu`-labelled suites on lavapipe (software Vulkan) under Xvfb
- The `gpu`-labelled suites on Windows, on WARP: through D3D11 and through
  D3D12, each on two runners that take half of the suites
- MSVC (Windows) and GCC (Linux) Release compatibility lanes (build + test)
- A web lane: Emscripten builds the shipped page and the lifecycle harness
  in `tests/web/` against the Linux Release lane's shader cook, then
  headless Chromium runs the `web`-labelled tests (the page boots and runs
  frames; maxFrames, quit and a fatal frame each close every engine tier
  and a second bootstrap in the same page runs clean; a save survives a
  page reload, since web saves live on an IndexedDB-backed mount). It
  waits for the build matrix for that cook, and restores the Linux
  sources cache without saving one of its own
- Determinism hash comparison across every platform and build
  configuration, through the production pipeline
- `cppcheck` static analysis plus the audit gates (source comments, comment
  quality, module dependencies, dependency pins, content attributes, test
  timing, error handling, portable fopen, duplicate primitives, VFS bypasses,
  asset metadata paths, asset identity, shader variants, document references,
  array value-initialization)
- `clang-tidy` with warnings-as-errors
- ASAN/UBSAN and TSAN sanitizer lanes, which build and run the unit suites and
  a set of integration suites, most of which drive the whole frame pipeline
  with its worker threads (`cmake --build build --target
  engine_sanitized_tests`, then the label `sanitized`)
- Coverage with a minimum-threshold gate
- Benchmark runs gated against `tests/benchmark/perf_baseline.json`
- A final quality gate that requires all of the above

## Lua gameplay scripting

The runtime exposes an `engine` table to Lua scripts.

Each script file runs in a namespace of its own, so a global one script
defines is invisible to the others (decision 0029,
`engine_integration_lua_script_namespaces`).

- **Read-only API.** The `engine` table, the service namespaces,
  `Components`, the standard libraries and the value types' metatables
  refuse every write, by assignment, `rawset`, `table.insert` or
  `setmetatable`, with "attempt to modify a read-only table". Reads cost
  nothing extra.
- **Rebinding is local.** `engine = nil` or a script's own `update`
  changes only that script's namespace.
- **Sharing.** Scripts share data through the one writable `shared`
  table, a module table `engine.require` returns, or an entity's
  components.
- **Callbacks.** The engine calls a host script's global function by
  name, looking in the newest host script that defines it, then in
  `shared`.
- **Collector.** `collectgarbage` answers `count`, `collect`, `step` and
  `isrunning`, and refuses the options that stop or retune it.

**Editor support.** The console command
`lua_definitions engine.d.lua [script ...]` writes the API's Lua Language
Server definitions to a path inside the project. With the file in a
workspace, VS Code's Lua extension, or any editor that runs the language
server, gives autocompletion, hover text and type errors. The engine writes the file from the running VM and the
World's reflection, never by hand. It holds:

- every `engine.*` function, with the signature its registration declares
  (`engine_integration_lua_definitions` fails on any function, here or on
  a math value, that declares none);
- the service namespaces;
- a class per component, of its reflected fields;
- `get_component`, typed per component;
- `get_property`, typed per property each named script declares, read
  from its source without running it, as the Inspector reads it;
- `vec2`, `vec3` and `quat`, with their methods and operators.

An entity script's callbacks receive the entity's handle as `self`. The
language server takes a first parameter named `self` to be the script's
own table, so the sample's callbacks declare `---@param self Entity`.

In CI, the language server's checker runs over the sample's scripts
against these definitions and finds no type error, and it reports each
seeded wrong-typed call, one of them passing a property where its type does
not fit (`engine_integration_lua_definitions`,
`tools/ci/check_lua_types.py`).

A run holds up to 1,024 distinct script files, entity scripts and
`engine.require`d modules together. Past that a script does not load,
and the Log names each refused file once.

`engine.start_coroutine`, `engine.on_collision_handler`,
`engine.on_trigger_handler`, `engine.on_anim_event_handler` and
`engine.pool_create` return an id, or `nil` and a reason. The reason separates
a bad argument from a full table. The tables hold 1,024 coroutines, 64
collision handlers, 64 trigger handlers, 64 animation event handlers and 64
pools of up to 1,024 entities each.
The first refusal by a full table logs a Warning.

`print` writes to the log, so its line shows in the editor's Log panel and
the log file, prefixed by the calling script's path and line, at Info
(`engine_integration_lua_print_log`). Every message names a script by its
path in the project, such as `assets/scripts/<name>.lua:12`, wherever the
project's folder is (`engine_unit_lua_error_diagnostic`).

An `engine.*` call given an entity it cannot act on still returns `false`
or `nil`. This covers a value that is not a handle, a handle from before
the last scene load, or one naming a destroyed entity. The first such
call from each script line logs a Warning naming the file, the line, the
binding and the reason (`engine_integration_lua_entity_argument_report`).

Engine services are also grouped into namespaces, as Unity's scripts reach
`Physics`, `Input` and `Time`. The namespaces are `Physics`, `Audio`,
`Scene`, `Input`, `Time`, `Random`, `Debug`, `Navigation` and `Assets`.
Some examples: `Physics.raycast`, `Audio.play`, `Scene.load`,
`Scene.find`, `Input.is_key_down`, `Time.delta`, `Random.int`.

- Each member is the `engine.*` function it stands for: `Audio.play` is
  `engine.play_sound` and `Time.delta` is `engine.delta_time`. A call
  behaves the same through either name.
- One table in `scripting/src/service_namespaces.cpp` lists them
  (`engine_integration_lua_service_namespaces`).
- An entity's own settings, such as a collider's friction or an Audio
  Source's playback, stay on `engine.*` until component views carry them.

`engine.get_component(entity, Components.LightComponent)` returns a view
of one component, as Unity's `GetComponent` returns one. `Components`
names each persistent component by its scene key
(`Components.Transform`) and answers `nil` for any other name.

- **Fields.** A view reads and writes each reflected field by its C++
  name (`view.intensity`, `view.position`) as a number, an integer, a
  boolean, a `vec2`, `vec3` or `quat`, or an `{x, y, z, w}` table for a
  four-wide value.
- **Freshness.** A view is a copy taken when it is got, a change queued
  earlier in the same hook included; get it again to see a later one.
- **Writes.** Setting a field changes the view and gives the entity the
  whole component, at once in the World's mutation phase or queued for
  its next flush, as every `engine.*` setter does. A Transform write moves
  the entity as `engine.set_position` does, waking its body.
- **Refusals.** An entity without the component gives `nil`. Each of
  these raises an error and leaves the view and the World unchanged: an
  unknown type, a field the type does not reflect, a value of the wrong
  kind or outside an integer field's range, a value the World refuses,
  and a write to the script list, the script properties or a foliage
  patch, which are too large for a script write.
- **Evidence.** A test reads every reflected field of every persistent
  component from Lua and compares it with C++. It writes every field the
  World keeps whole through views and checks the flush leaves what the
  World makes of each write. It also makes the same edits through
  `engine.*` setters and through views, applied at once and queued, and
  checks both leave the same state hash and components
  (`engine_integration_lua_component_views`).

An entity runs up to eight behaviours, each a script, as a Unity
GameObject carries several MonoBehaviours. The Script section in the
Inspector lists them. Each one has its script, an Enabled switch and its
property fields, and, once there are two or more, a menu beside its name with
Move Up, Move Down and Remove Behaviour; Add Behaviour appends another. Add,
remove and reorder are each one undo step that keeps every property value
with its script (`engine_unit_editor_script_properties`,
`engine_unit_editor_script_behaviour_rows`).

- **Lifecycle.** Each behaviour begins, ticks and ends on its own, in list
  order (`engine_integration_script_behaviours`).
  - A disabled behaviour is neither begun nor ticked.
  - One enabled after its entity began play begins before its first tick.
  - One whose hook raises an error stops alone until its script reloads,
    and the entity's other behaviours run on.
  - `on_end_play` reaches every behaviour that began, a since-disabled one
    included, and none that never began.
- **Storage.** One enabled behaviour is saved as the bare script path the
  format has always used, so existing scenes and prefabs are unchanged.
  Any other list is an array, with a disabled entry written as
  `{"scriptPath": ..., "enabled": false}`
  (`engine_unit_world_script_behaviours`).
- **Limits.** One entity runs a script at most once. A World holds 8,192
  scripted entities, and one more is refused with a logged reason.
  `engine.add_script_component(entity, path)` still gives the entity
  exactly that one behaviour.

A script's tunables are properties: values each entity using the script
sets in the Inspector instead of in the script's source, as Unity shows a
MonoBehaviour's public fields. The script declares them in one literal
table at its top level, and reads them for an entity with
`engine.get_property(self, name)`:

```lua
local M = {}
M.properties = {
    speed = 0.25,                       -- float: a number with a '.'
    lives = 3,                          -- integer
    label = "Player",                   -- string
    enabled = true,                     -- bool
    amplitude = { type = "float", default = 2.0, min = 0.0, max = 10.0,
                  tooltip = "How far the platform travels" },
    offset = { type = "vec3", default = { 0, 1, 0 } },
    tint = { type = "color", default = { 1, 0.5, 0 } },  -- alpha 1
    gait = { type = "enum", values = { "walk", "run" }, default = "run" },
    target = { type = "entity" },  -- starts empty
    look = { type = "asset", kind = "mesh" },  -- starts empty
    body = { type = "component", of = "RigidBody" },  -- starts empty
}

function M.on_tick(self, dt)
    local speed = engine.get_property(self, "speed")
end
```

- **Inspector.** The Script section shows each declared property as a
  typed field under the script's path (`engine_unit_editor_script_properties`).
  - The editor reads the declarations from the script's text without
    running it, as Defold's editor reads `go.property`.
  - Only literals are read: a computed default or a declaration inside a
    function is listed under the section with its line
    (`engine_unit_script_property_scan`).
  - A suite runs every shipped script in a Lua VM and checks the
    Inspector reads the same properties, types and defaults
    (`engine_unit_script_property_parity`).
- **Storage.** An entity stores only the values that differ from the
  script's defaults, in `"ScriptProperties"` in the scene or prefab.
  - Changing a default in the script reaches every entity that did not
    change it.
  - A changed value is highlighted and its right-click menu offers Reset
    to Default.
  - A value the script no longer declares is kept, never dropped, and
    listed under the script's fields with a button that removes it
    (`engine_unit_world_script_properties`, `engine_unit_editor_item_lists`).
- **Reading in Lua.** `engine.get_property` keeps Lua's integer or float
  subtype, returns a vec3 as an `engine.vec3` and a color as a table with
  `r`, `g`, `b` and `a` (`engine_integration_lua_script_properties`).
  - Inside a behaviour's own hook it reads that behaviour's value, so two
    behaviours may declare the same name. Read for another entity, a name
    resolves to the first of its behaviours that declares it.
  - A stored value whose type the script has since changed reads the
    default.
  - An undeclared name reads `nil`.
  - Each such problem logs one Warning per script and property, naming
    both. A stored value the script refuses — another type, an enum value
    it no longer lists, a name it no longer declares — is reported as its
    behaviour begins play, before any hook runs, whether or not anything
    reads it.
- **Vectors and colors** are declared in the table form with `type =
  "vec3"` or `"color"`; a default lists three numbers, or for a color three
  (alpha 1) or four. A color is in linear light, as every colour the
  engine takes is; the Inspector shows and picks its sRGB encoding, as the
  material and light colours do, and edits a vec3 as three fields. A scene
  stores them as a three- or four-number array.
- **Enums** list their values as strings; the default is one of them, or
  the first when none is named. The Inspector shows a menu of the values,
  and the property is stored, and read in Lua, as the chosen string. A
  stored value the script no longer lists falls back to the default with
  a Warning.
- **Entity references** (`type = "entity"`, no default) name another
  entity of the scene, as a Unity field of type GameObject does. The
  Inspector picks one from the scene's named entities, `engine.get_property`
  returns a handle to it, or nil when it is empty or that entity is gone,
  and a scene stores it as `{"entity": <persistent id>}`. A prefab keeps a
  reference to one of its own members, and each instance's reference names
  its own member; one to an entity outside the prefab is left empty with a
  Warning (`engine_unit_world_script_properties`). Duplicate and Paste
  remap it as they do a hierarchy's other references.
- **Asset references** (`type = "asset"`, `kind = "mesh"`, no default)
  name an asset of one kind, as a Unity field of type Mesh does. The kind
  is an asset type's label in lower case, spaces as underscores (`mesh`,
  `texture`, `material`, `sound`, `prefab`, `anim_controller`). The
  Inspector picks one with the asset picker of that kind; a scene stores
  its persistent identity, `{"asset": "<guid>#<local id>"}`, so a rename
  or a move costs it nothing; and `engine.get_property` returns the id
  the asset has this session, which `engine.set_mesh` and the other asset
  bindings take, or nil when the property is empty or no asset carries it
  (`engine_integration_lua_script_properties`).
- **Component references** (`type = "component"`, `of = "<scene key>"`, no
  default) name a component on another entity, as a Unity field of type
  Rigidbody does. They are entity references whose picker offers only the
  entities carrying that component, stored as an entity reference is, and
  `engine.get_property` returns a view of that component, as
  `engine.get_component` does, or nil when the property is empty or the
  entity has none (`engine_integration_lua_script_properties`).
- **Limits.** A script declares up to 16 properties of the types bool,
  integer, float, string, vec3, color, enum, entity, asset and component.
  A string holds up to 47 bytes, and an enum lists up to 16 values in 256
  bytes.

Current script conventions in the sample's `assets/`:

- A script attached to an entity (its `ScriptComponent`) is a module
  returning a table of hooks
	- `M.on_begin_play(self)` is called once when play starts, or when
	  the entity is created during play. It may spawn entities and attach
	  scripts; an entity spawned there begins play later in the same frame
	- `M.on_fixed_tick(self, dt)` is called once per fixed step, with the
	  fixed delta, just before that step's physics: it reads the state the
	  step before it simulated, and what it writes moves its own step, so a
	  controller behaves the same at any frame rate. Input queries made
	  inside it (`engine.is_key_pressed`, `engine.is_key_released`,
	  `engine.is_action_pressed`, `engine.is_action_released`, gamepad
	  and mouse reads) answer for that
	  step alone, so a tap is seen once whatever the frame rate: gameplay
	  that reacts to input belongs here. What each step read can be
	  recorded to an input log and replayed, reproducing the run at any
	  frame rate (`core::begin_input_recording` and
	  `core::begin_input_replay` in `core/include/engine/core/input.h`;
	  the editor's Record Play and Replay check the replay against
	  the recording through `engine/runtime/play_recording.h`); input
	  read in `on_tick` is not recorded
	- `M.on_tick(self, dt)` is called once per rendered frame that
	  advances simulation (not once per fixed step), before that frame's
	  fixed steps; `dt` is that frame's total simulated time, summing
	  every catch-up fixed step
	- `M.on_end_play(self)`, `M.on_save_state(self)`, and
	  `M.on_reload(self, state)` cover teardown and hot reload; a saved
	  module that fails to load changes nothing, and `on_save_state` runs
	  only once the new module has loaded. On an
	  editor Stop, `on_end_play` runs before the authored scene is
	  restored, so it reads the state the session ended in. It runs
	  too when the run ends with the game still in play: the window
	  closed, File > Exit or Close Project, an agent's `quit`, a frame
	  limit (`engine_integration_session_end_with_run`)
	- Legacy `on_start`/`on_update`/`on_end` names remain as fallbacks
	- Every hook visits the scripted entities in one order, each entity's
	  behaviours in list order, and the entities by ascending
	  entity index: the scene file's own entity order, which a save and a
	  load keep, with entities spawned during play in the slot they take.
	  Removing and re-adding a script does not move its entity. Editor
	  Play rebuilds the scene from the snapshot it takes, as Stop does
	  and as the player loads it, so the first Play after an edit runs
	  exactly as every later one and as the shipped game
	  (`engine_integration_play_matches_reload`)
- Scene-level module example that spawns a controllable player and
  physics props when play begins (`assets/samples/playground.lua`, run by
  `assets/samples/playground.scene`; `engine_integration_playground_sample`
  plays it)
- Entity behavior module example (`assets/scripts/player.lua`); the
  island's platform, rock, player and controller scripts declare their
  tunables as properties, so two platforms sweep differently from one
  script
- Reusable utility module example (`assets/lib/utils.lua`)

Current scripting/runtime support in the tree includes:

- Spawning entities
- Setting transforms and materials
- Adding rigid bodies and colliders
- Reacting to key input, collisions and trigger volumes
- Scheduling timers with `engine.set_timeout()` and `engine.set_interval()`
- Coroutine helpers such as `engine.wait()`, `engine.wait_frames()` (fixed
  simulation steps, not rendered frames), and `engine.wait_until()`
- Sandbox, generated binding, and hot-reload coverage in integration tests

Positions, directions and rotations are values, as Unity's `Vector3`
and `Quaternion` and Godot's `Vector3` and `Quaternion` are:
`vec2(x, y)`, `vec3(x, y, z)` and `quat(x, y, z, w)`, with `+`, `-`,
`*` by a number, `/`, unary `-`, `==` and fields `.x`, `.y`, `.z`,
`.w`. A value never changes; arithmetic makes a new one. `vec3` has
`length`, `length_sq`, `normalized`, `dot`, `cross`, `distance`, `lerp`,
`move_towards`, `exp_decay`, `smooth_damp` and `reflect(normal)`, which
bounces a direction off a surface with that unit normal, and the constants
`vec3.zero`, `one`, `up`, `down`, `left`, `right`, `forward` (-Z, the way
a camera looks) and `back`. `quat` has `quat.euler(pitch, yaw, roll
[, order])` in radians (the default order is YXZ, the Inspector's;
`"XYZ"` and the other four are accepted), `quat.angle_axis(radians,
axis)`, `quat.from_to(a, b)`, `quat.look_rotation(forward [, up])`,
`slerp`, `nlerp`, `rotate_towards`, `angle`, `inverse`, `to_euler`, and
`forward`, `right`, `up` and `back`; `q * v` rotates a vector and
`q1 * q2` composes, right-hand first. Every binding that takes a point,
direction or colour as three numbers also takes a `vec3`, and
`set_rotation` a `quat`, so `engine.set_position(e, p + vec3.up)` and
`engine.raycast(origin, dir, 50)` work; a value of the wrong kind is
refused like a non-number. Getters still return numbers, and
`vec3(engine.get_position(e))` makes a value of them;
`engine.get_forward(e)`, `get_right(e)` and `get_up(e)` give an entity's
axes. The `math` table adds `lerp`, `inverse_lerp`, `remap`, `clamp`
(which refuses bounds out of order), `saturate`, `smoothstep`,
`move_towards`, `move_towards_angle`, `exp_decay` (an approach that
converges at the same rate whatever the step), `smooth_damp(current,
target, velocity, smooth_time, dt [, max_speed])`, which returns the value
and the new velocity, `wrap_angle`, `delta_angle`, `lerp_angle`,
`wrap(value, length)` and `ping_pong`. All of it is the engine's own math
in single precision, so a script turns and blends exactly as engine code
does, on every platform (`engine_unit_lua_math_values`,
`engine_integration_determinism`). Colour values come with the colour
type (#1126).

Only a Camera renders the game, as in Unity and Godot. The Game view and
the player draw the highest-priority active Camera component, from its
entity's transform; with none, they show black, and the editor's Game
view says so and offers **Create Camera** (also Entity > Camera and the
Entities panel's right-click menu). A camera only renders. Following a
character is a script moving the camera's entity, e.g.
`engine.set_position(cam, x, y, z)` then `engine.look_at(cam, px, py, pz)`.
A Spring Arm (`engine.add_spring_arm`) works only on an entity with a
Camera: it holds the Camera behind the entity, closer in before a collider
in the way, and looking along the arm even with no room left
(`engine_unit_spring_arm_view`). No script reaches the editor's Scene view
camera, and there is no hidden script camera
(`engine_integration_game_camera_gpu`,
`engine_integration_camera_producer_removal`,
`engine_unit_editor_entity_menus`). While the editor is not playing, the
Game view shows the camera Play would start from, as each edit leaves it: the
one now preferred, its spring arm as long as it comes to rest. In a paused
game a blend from one camera to the next stands still
(`engine_integration_pipeline_camera_rest`).

A Camera, a Spring Arm and a Scene Capture hold only numbers a picture can
be taken with. Any other, such as a far plane before the near one or a view
of no height, becomes the nearest that works: in the Inspector as it is
typed, so the field shows it (`engine_unit_editor_view_values`), and in a
scene as it loads, with a warning that names the object, the value and what
it became (`engine_unit_world_views`). `engine.add_camera_component` and
`engine.set_camera_component_blend_speed` refuse one instead and return
`false` (`engine_integration_camera_ingress_lua`). A speed of 0 is at once:
a Spring Arm with a **Lag Speed** of 0 does not lag, and the game cuts to a
Camera with a **Blend Speed** of 0, with no frame from between the two
(`engine_unit_camera_rest`, `engine_integration_pipeline_camera_cut`).

A mesh is on **render layers**, layer 0 by default, and a camera draws
only the meshes on a layer in its **Culling Mask**, every layer by
default, as Unity's layers and Godot's `layers` and `cull_mask` are; a
mesh the camera hides casts no shadow in its view, and still shows in the
scene captures and reflection probes that see it. A mesh's **Cast
Shadows**, on by default, takes it out of every shadow map and leaves it
lit and shadowed; its **Receive Shadows**, on by default, lets no shadow
map darken it while it still casts its own, on the deferred and the
forward path alike (`engine_integration_receive_shadows_gpu`). All four
are in the Inspector and written to a scene only when changed (`engine_integration_render_prep_layers`,
`engine_unit_render_layer_serialization`,
`engine_unit_shadow_caster_flush`). A Reflection Probe and a Scene
Capture have a **Culling Mask** of their own, every layer by default,
which leaves the meshes on no layer of it out of their bake or capture,
so a mirror can leave out the player's own body
(`engine_integration_render_prep_layers`,
`engine_integration_offscreen_draws_gpu`,
`engine_unit_render_layer_serialization`). A Light, Point Light and
Spot Light have a **Culling Mask** too, every layer by default, and light
only the meshes on a layer of it, as Unity's light culling mask and
Godot's `light_cull_mask` do, on the deferred and the forward path alike;
a mesh outside it casts none of that light's shadow either
(`engine_integration_light_mask_shadows_gpu`,
`engine_unit_shadow_caster_flush`,
`engine_integration_light_culling_mask_gpu`,
`engine_unit_forward_light_selection`, `engine_unit_light_culling`,
`engine_unit_render_layer_serialization`). Scripts read and write all
of these: `engine.set_render_layers(e, mask)`, `set_cast_shadows(e, on)`,
`set_receive_shadows(e, on)`, `set_camera_culling_mask(e, mask)` and
`set_light_culling_mask(e, mask)`, each with its `get_` twin, a mask being
an integer of 32 bits (`engine_integration_lua_render_layers`). A project
names its render layers in Edit > Project Settings... > Rendering, as
Godot's `layer_names/3d_render` do, apart from its collision layers; the
names only label the bits, and the Inspector's Render Layers and Culling
Mask menus list the layers by them (`engine_unit_project_document`,
`engine_unit_editor_project_settings`).

An object whose Scale is negative on one axis, or on all three, is drawn
as its mirror image, its shadow with it, and so is what stands under it
in the Entities panel: a mesh, a Mesh Scatter, a Decal
(`engine_integration_mirrored_draw_gpu`). A light, a Scene Capture, a
Camera, a Spring Arm and a Particle Emitter under it point the way its
mirrored model does, while the picture a camera takes stays unmirrored
(`engine_integration_mirrored_carrier`, `engine_unit_particle_emitters`),
and an object dragged under it or out from under it keeps its place in the
world (`engine_unit_command_history`).

A camera's **Overlay Layers**, none by default, are drawn over its
finished image instead of into the scene, after exposure, the display
transform and FXAA, as Unity's Render Objects after post-processing are:
a mesh on one of them shows its material's colour exactly (albedo times
its albedo map plus emissive, blended by its opacity), unlit, unshadowed,
in no capture or probe, and over every scene surface whatever its depth,
for a UI plane, a mask or a colour key
(`engine_integration_overlay_layer_gpu`,
`engine_integration_render_prep_layers`).

Surfaces darken where they meet by **ambient occlusion**, so that an
object reads as standing on what it touches. The Rendering panel's Ambient
Occlusion (`r_ssao`, on by default) finds, from the depth and normals the
deferred path draws, how much of the light from all around each pixel
misses, and takes that much off its ambient light. Direct Occlusion
(`r_ssao_direct`, 0 to 1, a half by default) is the share of it that light
shining on the surface loses too, as Unity's Direct Lighting Strength and
Godot's `ssao_light_affect` are: in full sun ambient light is a small part
of what a surface shows, and darkening that alone would leave no contact
to see on the side of a prop its shadow falls away from. A surface drawn
forward takes none (`engine_integration_ssao_contact_gpu`,
`engine_unit_editor_rendering_panel`).

A **Decal** (Add Component, Rendering) projects its material onto the
opaque surfaces inside its box, as Unreal's Deferred Decal and Unity's
Decal Projector do: its Size is the box's metres along the entity's own
axes before its scale, centred on the entity, and it projects down the
entity's -Y axis, its material's albedo map running along the box's X
(U) and Z (V). It covers the surface's colour by its material's albedo
times that map, by the material's opacity times the map's alpha, and
keeps the surface's metallic, roughness and normal, so the decal is lit,
shadowed and occluded as the surface under it is. Its Render Layers,
every layer by default, are the layers whose surfaces it covers, so a
road marking can leave the cars on it alone; where decals overlap, a
higher Sort Order draws over a lower and equal ones draw in entity
order. Decals draw on the deferred path; a view drawn forward
(`r_deferred` off, or a device the deferred path is unavailable on)
shows none, and neither do the transparent and non-physically-based
surfaces the deferred path draws forward. A decal covers whatever stands
in its box, a skinned or moving mesh included, so leave a moving
surface's layers out of a decal that should not slide across it. The
`decal_draws` console command reports the decals the last frame drew
and, while `r_gpu_times` is on, the time their pass took
(`engine_integration_decal_gpu`, `engine_unit_decal`,
`engine_unit_console_command_specs`).

A **Mesh Scatter** (Add Component, Rendering) scatters copies of one mesh
through a box around its entity, as Unreal's Procedural Foliage Spawner
and Godot's MultiMesh populate do. Each of its Count instances
(up to 1,048,576) takes a random place in the box (its Size, in metres
along the entity's own axes before its scale), a random turn about the
entity's Y axis when Random Turn is on, and a uniform scale between Min
Scale and Max Scale. Its Seed decides every one, the same on every
machine and each from its own index, so raising the Count adds
instances without moving the ones already placed. The instances take
the scatter's mesh, material, Render Layers and Cast and Receive
Shadows. Where the device culls with compute and draws indirectly, a
scatter with a physically based, opaque material
is a GPU instance set: its instances are written once into a device
buffer of world-space matrices (again only when the scatter or its
entity changes), a compute dispatch culls them against each view into a
list of the instances it keeps, and the G-buffer (or, on the forward
path, the opaque pass after its runs) draws the list with one indirect
draw, so every
instance draws and the CPU's cost does not grow with the count
(`engine_bench_scatter_frame`: a still frame at 1,000,000 instances
costs about what it does at 10,000).
Elsewhere (`r_instance_sets` off, another shading model or alpha mode,
a device without compute) render prep draws the
first 2,048 instances, each culled by its own bounds and batched into
instanced draws, and the Inspector says so past that count. A set
casts its own shadows, every instance culled on the GPU against each of
the directional light's cascades and each spot map and point face, and a
scene capture culls and draws the set the same way, through its own
list, as does a reflection probe as it bakes, culling the set against
the cube of its capture distance. The camera also skips the instances
hidden behind what it draws, a wall or a hill, culling in two phases as
Nanite does: first against its last frame's depth, then what that hid
again against this frame's, so whatever comes into view is drawn on the
frame it does (`r_instance_occlusion`, on by default;
`engine_integration_instance_occlusion_scene_gpu`). Instances
carry no motion, so a moving scatter gives temporal anti-aliasing no
velocity (`engine_integration_render_prep_scatter`,
`engine_integration_mesh_scatter_gpu`, `engine_unit_mesh_scatter`).

A camera's image is finished by its **Post Profile** (a `.postprofile`
asset, made with Create > Post Profile in the Assets panel, picked in the
Camera's Inspector and edited in the Post Profile Editor, which opening one
in the Assets panel or Edit Post Profile... on
the Camera opens, a document of its own with its own undo and Save, as
the Particle System Editor is; a camera uses the saved profile from the
next Play), as a Unity camera's volume profile finishes its image: the display transform (`reinhard`, `aces`,
`uncharted2`, or `neutral`, Khronos PBR Neutral, which leaves an
authored colour's hue and value where they were placed below its
compression knee), the exposure ahead of it, and a colour grade: a LUT
strip texture of N cells of N x N texels side by side (256 x 16 for 16
cells, as Unity and Unreal export them; blue picks the cell, red runs
across it and green down it) blended in at the profile's strength. The
Game view takes the profile of the camera it renders from, so two cameras
can finish one scene differently; a camera with none, and the editor's
Scene view, finish with the `r_tonemap_operator` (0 to 3, 3 neutral) and
`r_exposure` cvars and no grade. A profile or LUT that will not load is
reported once and the view finishes without it
(`engine_integration_post_profile_gpu`, `engine_unit_post_profile`,
`engine_unit_camera_post_profiles`). Import a LUT with its colour space
left at Auto or Linear: its texels are display colours read as data.

A **Post Volume** (Add Component, Rendering) finishes the Game view with
its own Post Profile while the camera stands inside its box, as Unreal's
Post Process Volume and Unity's Volume do: its Half Extents are metres
along the entity's own axes before its scale, its Weight is how much of
the profile it applies, and within Blend Distance metres outside the box
that weight falls linearly to none. A Global volume covers the whole
scene. Volumes apply over the camera's profile, or the cvars when it has
none, in ascending Priority: the exposure blends in stops, the grade's
strength and the depth of field's and motion blur's settings blend
linearly, a grade only one side has fades in by its strength, and two
display transforms or two LUTs are each applied and their images mixed.
An effect only one side turns on, and a third look over a blend of two,
switch at half the weight (`engine_integration_post_volume_gpu`,
`engine_unit_post_volume`, `engine_unit_camera_post_profiles`). When the
Game view hands over to another camera, its finishing blends from what
the last camera showed to the new camera's by the new camera's blend
weight, as its pose does, so a cutscene camera's grade eases in with it.

A **Fog** (Add Component, Rendering) is the scene's own fog, as Unreal's
Exponential Height Fog and Unity's Lighting fog settings are: distance
fog that thickens away from the camera (None, Linear between Start and
End metres, or Exponential or Exponential Squared by Density), and
height fog lying below Base Height and thinning upward by Falloff, both
in its Color. The first Fog in the scene fogs every view of it, the
reflection probes' and scene captures' included, and a scene without one
has no fog, whatever the process's settings. The Rendering panel's Fog
section is a debug override: its Source is Fog Component by default (`set
r_fog_source scene`), These Settings (`cvars`) draws the `r_fog_*` and
`r_height_fog_*` settings below it instead, and None (`off`) draws none; a
setting the chosen Source or Distance Fog does not use is greyed, and says on
hover what would use it (`engine_integration_scene_fog_gpu`,
`engine_unit_scene_fog`, `engine_unit_editor_rendering_panel`). The sample's
playable scenes carry a Fog; the startup scene and the empty project
template, like Unity's empty 3D template, and the shading-models scene do
not.

A Post Profile can also give its camera a **depth of field**, as a
physical lens does: a focus distance in metres, an f-number and a focal
length in millimetres on a full-frame sensor, set in the Post Profile
Editor's Depth of Field section. A point blurs into its
thin-lens circle of confusion, up to two and a half percent of the image
height across; what is behind the focus plane blurs without bleeding over
what is in focus in front of it, and what is in front spreads over what is
behind, as Unreal's cinematic depth of field and Unity's Bokeh mode do
(`engine_integration_dof_gpu`, `engine_unit_post_profile`).

A Post Profile's **motion blur** smears what moves on screen as an open
shutter does: its Shutter is the share of the frame the shutter stays open
(0.5, a 180-degree shutter, by default), and Max Blur caps the longest
smear as a share of the image's width, as Unreal's Motion Blur Amount and
Max do. A pixel's motion is a moved mesh's own, from the velocity pass,
or else the camera's; a moving object smears over what is behind it, and
what is behind shows through its smear, while a frame with nothing moving
is left exactly as it was (`engine_integration_motion_blur_gpu`,
`engine_unit_post_profile`). The first picture after a cut to another
camera, of a scene just loaded, or of a Game view shown again is sharp too,
and so is the Game view while the editor is stopped: the way from one view
to another is no movement (`engine_integration_pipeline_view_continuity`).

Edges are anti-aliased by FXAA by default (`r_fxaa`). `r_taa` turns on
temporal anti-aliasing in its place, as Unreal's TAA and Unity's TAA are:
each frame is drawn shifted by a sub-pixel jitter, and blended into the
frames before it, so an edge converges to its coverage over a few dozen
frames and a still image keeps its exact levels. The frames before are
found where the camera's motion put them, and, for a mesh that moved
since the last frame, where its own motion put it: a velocity pass draws
each moved mesh's screen-space motion, and a pixel takes the motion of
the nearest surface around it, so background uncovered behind a moving
object is read from where it was uncovered. What a frame's neighbourhood
does not allow is clipped from the history, so nothing that moves or goes
leaves a trail (`engine_integration_taa_gpu`,
`engine_integration_taa_deferred_gpu`, `engine_unit_taa_jitter`,
`engine_integration_render_prep_motion`). An alpha-masked surface draws
its velocity through its mask, so its cut-outs keep the motion of what is
seen through them (`engine_integration_taa_masked_gpu`). Foliage in the
wind carries its sway's motion (`engine_integration_taa_foliage_gpu`). A
skinned mesh's change of pose carries no velocity of its own and relies
on that clipping.

A rigid body has a type, as in Jolt, Unity and Godot:
- **Dynamic** (the default): moved by gravity, forces and collisions.
- **Kinematic**: moved only by its velocity or a script. It pushes and
  carries what it touches but is never pushed back, feels no gravity and
  never sleeps. Use it for moving platforms, doors and lifts.
- **Static**: never moves.

A collision is reported to `on_collision` and the collision handlers only
when at least one of the two bodies can move. Two colliders that cannot
(static, kinematic, or asleep and undisturbed) have no response and report
nothing, as in Unity, so overlapping level geometry costs no events
(`engine_unit_collision_frame_events`).

A **Mesh** collider (Shape: Mesh in the Inspector, which names the entity's
own render mesh by default and offers a picker) collides with the triangles
of a mesh asset, as Unity's MeshCollider and Godot's ConcavePolygonShape3D
do, so an imported level needs no hand-placed boxes. It is static geometry:
a triangle mesh has no volume, so one on a body that moves collides with
nothing, and adding one there logs a warning. The engine builds a collision
mesh (a BVH over the triangles) from the cooked mesh the first time a
collider names it and shares it with every collider that names it; a mesh
that cannot be built is logged once and its collider collides with nothing.
Bodies rest on it, CCD stops fast ones at its triangles, and raycasts,
sweeps, overlaps and the character controller meet the triangles rather
than their bounds (`engine_unit_tri_mesh`, `engine_unit_tri_mesh_collision`,
`engine_unit_collider_mesh_resolution`,
`engine_integration_tri_mesh_pipeline`, which also holds the state hash
equal at 1, 2 and 8 workers).

A collider marked **Trigger** (the Inspector, or
`engine.set_trigger(e, true)`; `engine.is_trigger(e)` reads it) reports
overlaps instead of colliding, as Unity's triggers and Godot's areas do.
Bodies pass through it, it adds no mass to its body, and raycasts, sweeps
and overlap queries ignore it. `engine.on_trigger_handler(function(trigger,
other, phase) ... end)` is called with `phase` `"enter"` when a solid
collider begins overlapping a trigger and `"exit"` when it stops; remove
one with `engine.remove_trigger_handler(id)`. A pair reports only when at
least one side has a dynamic or kinematic body. Two triggers never report
each other, a sleeping body stays inside, and a destroyed participant
reports its exit as `nil`. Events reach the handlers once per rendered
frame in step order, each step's exits before its enters, ordered by
entity, not by storage. Up to 1,024 trigger overlaps are tracked at once;
past that the Log warns and events wait until the count falls
(`engine_unit_physics_trigger`, `engine_integration_lua_trigger_events`).

Shape casts come as `engine.sweep_sphere`, `engine.sweep_box` and
`engine.sweep_capsule(ax, ay, az, bx, by, bz, radius, dx, dy, dz,
max_dist [, mask [, skip_entity]])`, whose capsule runs between the
hemisphere centers a and b in any orientation, as Unity's `CapsuleCast`
does. Each returns the entity hit, the distance, the shape's center at
impact and the surface normal, or `nil` (`engine_unit_physics_query`).

Collision layers are the 32 bits of a collider's layer and mask. A project
names them and chooses which layers collide in Edit > Project Settings... >
Physics (Godot's layer names, Unity's Layer Collision Matrix); the names
only label the bits, so naming or renaming a layer changes no scene. Two
colliders collide when each one's layer is in the other's mask and the
matrix lets their layers meet; triggers follow the same rule. The
Inspector's Collision Layer and Collides With menus list the layers by the
project's names.
From Lua, `engine.layer_mask("Player", "Enemy")` returns the mask of the
named layers (Unity's `LayerMask.GetMask`; an unknown name is an error,
never a mask that means every layer), `engine.layer_bit(name)` the bit
index and `engine.layer_name(bit)` the name or `nil`;
`engine.set_collision_layer(e, bits)`, `engine.set_collision_mask(e, bits)`
and `engine.get_collision_layer(e)` / `engine.get_collision_mask(e)` read
and write a collider's. Every query takes a mask and hits only colliders on
those layers, ignoring the matrix as Unity's queries do: `raycast_all`,
the overlaps and the sweeps take it where their signatures show it, and
`engine.raycast(ox, oy, oz, dx, dy, dz, max_dist [, skip_entity [,
mask]])` after the skip entity. `~engine.layer_mask("Enemy")` is every
layer but Enemy; a mask that is not an integer fails the query with a
warning (`engine_unit_collision_layer_matrix`,
`engine_integration_lua_collision_layers`).

A Character Controller (Add Component > Physics, or
`engine.add_character_controller(e [, slope_limit [, step_offset [,
skin_width]]])`) moves its entity's own Capsule Collider the way Unity's
CharacterController does: `local grounded, collisions, ground =
engine.move_character(e, dx, dy, dz)` carries it by a displacement at once,
sliding along walls, climbing steps no higher than the step offset (0.3 m by
default), treating slopes steeper than the limit (45 degrees) as walls,
keeping the skin width (0.02 m) between it and what it touches, and keeping
a grounded character on the ground walking down. So a capsule that ends the
skin width above its mesh's soles stands the mesh on the ground, as the
sample's player does (`engine_integration_scene_footing`). `collisions` holds
`engine.COLLIDED_BELOW`, `engine.COLLIDED_SIDES` and `engine.COLLIDED_ABOVE`
bits, `ground` is what it stands on, and `engine.is_grounded(e)` reads the
last move. It is not a rigid body: gravity, jumping and speed are the
script's, as in Unity. Triggers and layers the matrix keeps apart never
block it; dynamic bodies block it without being pushed. The capsule stays
upright, and the entity must be a transform root, scaled uniformly, with no
rigid body or a kinematic one; `engine.get_character_controller(e)` and
`engine.remove_character_controller(e)` read and remove it
(`engine_unit_character_move`, `engine_integration_lua_character_controller`).
It walks on a Mesh collider's triangles and on a heightfield's cells: the
shape sweeps, overlaps, triggers and continuous collision meet terrain the
same way, never by its bounding box (`engine_unit_character_move`,
`engine_unit_physics_query`, `engine_unit_physics_trigger`,
`engine_unit_ccd`).

A Nav Mesh Surface (Add Component > Navigation) marks where agents walk, as
Unity's NavMeshSurface does. Its box (Half Extents, around the entity's
position, never rotated or scaled) and its agent (radius, height, the step
it climbs and the steepest slope it walks) set what its Bake button samples:
the static colliders inside the box, through the physics ray queries. Bake
writes the mesh to the surface's Nav Mesh File, a `.navmesh` asset, choosing
`assets/<scene>.navmesh` when it has none and never writing over another
file; a box with nothing walkable writes nothing. A loaded scene reads each
surface's file, again whenever a bake rewrites it; a file that is missing
or damaged leaves that surface without a mesh and is logged, and loading a
scene reports a missing one as `missing_nav_mesh`
(`engine_unit_nav_mesh_surface`, `engine_unit_editor_nav_mesh_bake`).
A build bakes the same files without the editor:
`engine_validate --bake-navmesh` loads each scene and writes every surface's
file through the Bake button's own path, byte for byte what the editor
writes, and `engine_validate --check-navmesh` fails on a surface whose file
is missing or no longer what its colliders bake, so CI refuses a stale mesh;
a surface never baked has no file name yet and is reported, since neither
mode edits the scene (`engine_unit_nav_mesh_surface_file`,
`engine_integration_engine_validate_navmesh`).
`local path, why = engine.find_path(sx, sy, sz, ex, ey, ez)` asks the mesh
whose box holds the start for the shortest walk to the end, as Unity's
`NavMesh.CalculatePath` does: `path` lists its corners as `{x=, y=, z=}`
tables, from the start to the end, each snapped onto the mesh. Otherwise
`path` is nil and `why` is `"off_mesh"` (the start or end is not on a
mesh), `"unreachable"` (no walkable route joins them), `"too_long"` (more
than 256 corners) or `"invalid"` (an argument that is not a number). A query
allocates nothing (`engine_integration_lua_navigation`).

A Nav Agent (Add Component > Navigation) walks those meshes, as Unity's
NavMeshAgent does: `engine.set_nav_destination(e, x, y, z)` sends it to a
point, its path is found on its next fixed step, and each fixed step it
walks the path at its Speed, speeding up and braking at its Acceleration so
it comes to rest at its Stopping Distance, and turns at its Angular Speed
to face where it walks. Base Offset is the height of the entity's origin
above the ground it walks. An agent with a Character Controller walks
through it, so it slides along what it meets; otherwise its transform is
set. `engine.nav_agent_status(e)` returns `"idle"`, `"pending"` (no mesh
loaded yet), `"moving"` or `"arrived"` with the path length left, or
`"failed"` with why: `"off_mesh"`, `"unreachable"`, `"too_long"` (more than
64 corners) or `"cannot_move"` (its controller refused). `engine.stop_nav_agent(e)`
stops it where it stands. Agents step after the scripts' `on_fixed_tick`,
in the order the World stores them, so a run is the same at any worker
count (`engine_unit_nav_agent`, `engine_integration_lua_nav_agent`). Agents
do not yet steer around each other or around obstacles that are not baked
into the mesh.

An Audio Source (Add Component > Audio) plays a sound from its entity
without a script, as Unity's AudioSource does: its Sound, chosen from the
project's sound assets, plays into its Bus (Master, Music or SFX) at its
Volume and Pitch, once or looping, from the entity's position, fading past
Min Distance at its Rolloff, or flat when Spatial is off. During play an
enabled source with Play On Start starts once; a spatial one follows its
entity, and its voice stops when the source is disabled, removed or
destroyed, its sound changes, or the scene is replaced. A sound that names
no catalogued asset, or will not load, is named once in the log and the
source stays silent. A one-shot that ended does not play again
(`engine_unit_audio_source_runtime`; its scene and prefab fields:
`engine_unit_audio_source_component`). In the editor, a sound whose file
is saved again reloads within a few polls: a source that was playing it
starts again on the new sound, a paused one when it resumes, and a file
that no longer decodes keeps the old sound
(`engine_unit_audio_sound_reload`, `engine_unit_audio_source_runtime`). Scripts drive a source by its
entity: `engine.play_audio_source(e)` plays it from the beginning, whatever
Play On Start says; `engine.stop_audio_source(e)` silences it until the
next play; `engine.pause_audio_source(e)` holds it and
`engine.pause_audio_source(e, false)` continues it; and
`engine.is_audio_source_playing(e)` reads whether it is sounding. Each
returns `false` for an entity with no source, and inside a hot reload each
waits for the reload to commit like any audio call
(`engine_integration_lua_audio_source`,
`engine_integration_hotreload_transaction`). An agent does the same with
`audio_source <id> play|stop|pause|resume|status`, which returns
`playing`, `paused` or `stopped` (`engine_player_mcp_audio_source`). In
the editor, a selected source's Preview button auditions its sound, flat
at its Volume, Pitch, Loop and Bus, until Stop, another selection or Play
ends it, and a sound selected in the Assets panel has a Preview button of its
own, which plays it once (`engine_unit_editor_audio_preview`); an agent
previews with `audio_preview <id> [true|false]` and
`sound_preview <path> [true|false]`. The Scene view draws a spatial source's
attenuation as two spheres: Min Distance, within which it plays at full
volume, and the distance where it has fallen to a tenth of that, by the
mixer's own model (`engine_unit_editor_audio_gizmo`).

A Particle Emitter (Add Component > Effects) plays a Particle System asset
(a `.particles` file) from its entity, as Unity's Particle System
component does. Its particles are simulated on the CPU once per fixed step,
from where the step has taken the entity, so a replay repeats them, and
drawn in the Game and Scene views as camera-facing billboards after the
scene's surfaces and before post-processing (#618 tracks GPU simulation).
Between two steps a frame shows them on their way, as it does the entity's
mesh, so they stay with an emitter that moves
(`engine_integration_carried_particles`,
`engine_integration_between_steps_gpu`).

- **The asset.** Emission rate, up to eight bursts a cycle and the cycle's
  duration and looping; the spawn shape (point, sphere, cone or box);
  lifetime, speed, size, rotation and spin ranges; gravity and drag;
  colour and size over life as up to eight linear keys; a texture sheet;
  ground collision with a bounce; and the texture, blend and softness it
  renders with. A member out of range, a malformed one, an unknown
  name or another version refuses the whole file, and a save keeps the
  members this build does not read (`engine_unit_particle_system`).
- **The emitter.** Enabled, Play On Start, World Space (off carries the
  particles along with the entity) and a Seed (0 derives one from the
  entity). Up to 4,096 particles per emitter; a spawn past the asset's
  Max Particles replaces the oldest particle alive. Disabling, removing or
  destroying the emitter, changing its asset or replacing the scene frees
  its particles, and an asset that names nothing catalogued is named once
  in the log (`engine_unit_particle_emitters`).
- **The editor.** Create > Particle System in the Assets panel makes one.
  Opening it there, or Edit Particle System... on an emitter, opens it in
  the Particle System Editor: every field in Emission, Shape, Motion, Color
  over Life (a gradient bar over its keys), Size over Life (the curve
  plotted over its keys), Rendering and Collision sections, each kept in its
  range as it is edited; and a preview of the asset simulated as it is
  edited, from the front, framed to what its particles span, which starts
  over at each edit and pauses or restarts on its buttons. The asset is a
  document of its own, as a material is: its own undo history, which Edit >
  Undo reaches while its panel was last focused, one step per drag; Save,
  which Ctrl+S does too while its editor is in use, and Reload from Disk; and
  closing it, opening another or quitting with it unsaved asks first
  (`engine_unit_editor_particle_document`,
  `engine_unit_editor_asset_editors`). Play loads the saved file.
- **Drawing.** Each particle is a quad facing the camera, its size wide
  and turned by its rotation, showing its texture sheet cell, or a soft
  round dot when the asset names no texture; a texture loads once per
  asset. Alpha particles are drawn over what is behind them, far to near;
  additive ones add their light, as fire and sparks do. Particles are
  depth tested against the opaque scene, and on the deferred path a
  particle fades over its asset's Softness where it meets opaque geometry;
  the forward path draws it with a hard edge
  (`engine_integration_particles_gpu`).
- **Scripts and agents.** `engine.play_particle_emitter(e)` starts the
  emission cycle again at the next fixed step, whatever Play On Start
  says; `engine.stop_particle_emitter(e)` emits no more and lets the
  living particles live out their lives; `engine.clear_particle_emitter(e)`
  removes them; and `engine.particle_emitter_count(e)` reads how many are
  alive as of the last fixed step. Each command returns `false` for an
  entity with no emitter, and inside a hot reload each waits for the
  reload to commit (`engine_integration_lua_particle_emitter`,
  `engine_integration_hotreload_transaction`). An agent does the same with
  `particle_emitter <id> play|stop|clear|status`, which returns the count
  (`engine_player_mcp_particle_emitter`).

Entities carry gameplay tags, as Godot's groups and Unreal's actor Tags
do, so scripts find what they act on without a unique name. Give tags in
the Inspector's Tags row under the name, or from Lua:
- `engine.add_tag(e, "coin")` returns `true`, or `false` and why;
- `engine.remove_tag(e, "coin")` and `engine.has_tag(e, "coin")`;
- `engine.get_tags(e)` returns the entity's tags in order;
- `local list, total = engine.find_entities_by_tag("coin")` returns the
  entities that carry it, in entity-index order, and how many do (the list
  holds at most 1,024).

A tag is 1 to 31 bytes of letters, digits, `_`, `-` or `.`, compared ignoring
case. Letters include Chinese, Japanese and Korean ones (`敌人` is a tag of six
bytes), as asset labels, collision-layer names, save slots and recording
names do. A decomposed spelling, such as `か` followed by a combining voiced
mark, is refused, so a name has one spelling only. An entity carries up to 8
tags. Scenes and prefabs save them as
`"Tags": ["coin", "gold"]` (`engine_unit_world_tag_set`,
`engine_integration_lua_entity_tags`, `engine_unit_editor_entity_tags`).

Set the type with the Inspector's Body Type or
`engine.set_body_type(e, "kinematic")`, and read it with
`engine.get_body_type(e)`. `engine.set_position`, `set_rotation`,
`look_at` and `set_scale` teleport an entity: its body keeps its type,
velocity and collisions, and wakes. Drive a moving platform with
`engine.set_velocity` on a kinematic body, so contacts see its motion
(`engine_integration_script_moved_bodies`, `engine_unit_body_type`).

Gameplay is written in scripts, as in Unity and Godot: the engine has no
built-in player controller, game mode, score store or cheat flags. Scripts
read input (`engine.is_key_down`, `engine.is_action_down`; the
`_pressed` and `_released` forms report the step a key or action goes
down or up, once each, as Unity's `GetKeyUp` and Godot's
`is_action_just_released` do — a tap shorter than a step releases an action
in the step after it pressed, and losing focus releases what was held:
`engine_integration_release_edge`), move entities
and bodies, and keep state across scene loads in Lua globals, which live
for the whole run (`engine_integration_scene_flow`); `engine.save_data` and
`engine.load_data` keep it between runs, in named save slots as Unreal's
`SaveGameToSlot` has them. Each takes an optional slot name, `"default"`
when left out: 1 to 31 bytes of letters, digits, `_`, `-` or `.`, case ignored
(`engine.save_data(t, "slot2")`); any other name is a Lua error rather
than a save somewhere else. A slot is `saves/<slot>.save` in the
project's per-user data, a one-line header (format version, save time,
payload length and checksum) and then the data, so a file cut off or
changed after it was written is caught rather than read as a shorter save.
`local data, status = engine.load_data(slot)` answers the table and
`"ok"`, or nil and why: `"absent"` (no save yet), `"corrupt"` (the file is
damaged or cut off, or it does not parse; the log says where),
`"unsupported"` (a newer build wrote it) or `"unreadable"`. A slot that
did not load is kept, never overwritten, as Unreal's `DoesSaveGameExist`
keeps a damaged slot apart from a missing one: `engine.save_data` refuses
that slot until the game calls `engine.discard_save(slot)`, which moves it
aside to `<slot>.save.discarded-<n>` (`engine_integration_save_corrupt_kept`).
`engine.list_saves()` answers every slot, sorted, as `{slot, saved_at,
bytes, status, legacy}` read from the headers alone, and
`engine.get_save_limit()` the largest save the project allows (4 MiB
unless Project Settings sets another); a project holds at most 256
slots. A `save.json` from before slots existed loads as the `"default"`
slot until the game next saves it, which moves it aside to
`save.json.migrated-<n>` (`engine_unit_save_data`,
`engine_unit_save_data_bindings`). The console's `spawn <prefab>
[x y z]` instantiates a prefab by a path inside the project, placed at
x y z when given while keeping the prefab's rotation and scale; anything
but three finite numbers refuses the command (`engine_integration_sandbox`). It changes the running game, so the
editor's Log runs it only in Play; in Edit mode it is refused, since the
entity would bypass undo and the unsaved-changes prompt: use the Entity
menu or drag the prefab in instead (`engine_unit_editor_console_commands`).
A prefab, a cooked mesh or a model dragged from the Assets panel into the
Scene view lands on what the cursor points at (the ground when nothing),
and dropped on an entity in the Entities panel it becomes that entity's
child; double-clicking one places it under the camera's focus. Each is
one Undo step. A prefab instance keeps every component and its
rotation and scale. A prefab holds the entity it was saved from as its
root and that entity's transform descendants, parents first, each naming
its parent by position, so one saved from an entity with children places
that whole hierarchy, under fresh persistent ids each time; a
descendants array of any other shape is refused with nothing created
(`engine_unit_prefab_hierarchy`). A reference among its members, a
mesh's scene-capture source or a script's entity property, names the
instance's own member; one to an entity outside the prefab is left
empty with a Warning. Duplicate and Paste remap the same references
onto the copies, keep one to an entity that was not copied, and empty
it in a paste into another document
(`engine_unit_editor_duplicate_entity`, `engine_unit_editor_entity_clipboard`).
A model places the mesh cooked from it, wherever that is; one with no
mesh yet is refused, and the Log says whether its import is still to come
or why it failed (`engine_integration_editor_asset_import`). A skinned
mesh plays the animation controller in its folder that drives its
skeleton, when exactly one does (`engine_unit_editor_asset_place`).

Up to four controllers are tracked, each in the slot it arrived in; a slot
is not reused by another controller while its own stays connected, so
unplugging the first leaves the second in slot 1. Actions and axes bound to
a gamepad button or stick read any connected controller, as Unity's and
Godot's unpaired actions do, and so do `engine.is_gamepad_connected()`,
`engine.is_gamepad_button_down(button)` and `engine.gamepad_axis_value(axis)`
with no slot. Pass a slot from 0 (`engine.is_gamepad_button_down(button, 1)`,
`engine.gamepad_axis_value(axis, deadzone, 1)`) to read one player's own
controller; `engine.gamepad_count()` says how many are connected
(`engine_unit_input_map`, `engine_unit_input_ingress_lua`).

A mouse-look game takes the cursor with `engine.set_cursor_mode(mode)`:
`"visible"`, `"hidden"`, `"confined"` (kept inside the window) or
`"captured"` (hidden and held, so motion keeps arriving at the screen edge),
as Unity's `Cursor.lockState` and Godot's `Input.mouse_mode` do;
`engine.cursor_mode()` reads the request back. The mode holds while the
game has focus and the cursor is free otherwise: when the window loses
focus, in the editor when the Game view does (Shift+F1 takes the focus
back, as in Unreal's Play In Editor), and when the session stops
(`engine_integration_cursor_mode`).

Scripts run sandboxed: `io`, `os`, `debug` and `package` are not there, all
scripts share a budget of Lua instructions per frame (1,000,000 by default;
a script that runs past it stops with an error rather than freezing the
game, and only that script stops: the hooks after it that frame are
skipped and run again the next (`engine_integration_lua_hardening`)), and
the Lua allocator is capped (64 MiB by default). A project sets
its own limits in Edit > Project Settings..., 0 for unlimited; they are
saved in its `.project` document (an optional `"scripting"` object with
`instructionLimit` and `memoryLimitMiB`, left out while both are the
defaults), take effect at once, and apply wherever the project runs,
editor or player (`engine_unit_editor_project_settings`,
`engine_integration_project_open`). Its collision layers are saved there
too, as an optional `"physics"` object: `"layers": [{"bit": 3, "name":
"Player"}]` and `"ignoredPairs": [[3, 4]]`, left out while every layer is
unnamed and every pair collides. Its largest save slot, set in Project
Settings > Saves from 1 to 256 MiB, is saved as `"saves": {"maxSlotMiB":
16}`, left out at the 4 MiB default; a lower limit still loads the larger
saves written before it.

Every save of the `.project` document stamps the engine version that wrote
it, as `"engine": "0.1.0"` under `"identity"`, as Unreal's `.uproject`
records its engine. A project a newer engine saved is refused with that
reason before anything else is read; one an older engine saved, or one from
before the stamp, opens (`engine_unit_project_document`,
`engine_integration_project_open`).

The scripting surface is still evolving. Some APIs are generated from annotated accessors, while the hand-written surface lives in domain binding translation units under `scripting/src/` (entity lifecycle, body, mesh/material, physics, lights, camera, audio, input, timers, coroutines, and more).

## Assets and mesh conversion

Copy a file into the project's asset folder with any program, and the editor imports it when its window gets the focus back, as Unity and Godot do. It waits until the folder has been still for a moment, so a copy still under way is left to finish; Refresh in the Assets panel takes the folder in at once, and tries again what failed (`engine_integration_editor_asset_settle`). Each new file and folder gets a `.meta` beside it that holds its identity, so a material or a scene can use it straight away. The asset packer then cooks each model and surface that was never cooked, and makes the picture of each texture whose tile has none, in the background and one at a time (`engine_integration_editor_asset_import`), while the status bar names the one it is on and counts the others (`engine_unit_editor_chrome`). What you change in another program later is imported again the same way: a model once its file, its `.bin`, an image it names, its import settings or its folder's change, or once one of its cooked files was deleted or replaced, a surface alike, and the picture of a texture (`engine_integration_editor_asset_changes`, `engine_integration_editor_surface_cook`). What is in the files decides, so one that was only saved again is left as it is. An import that fails is reported once in the Log with the reason, which the Inspector shows too (`engine_unit_editor_asset_details`) and which names the `.bin` a `.gltf` was copied without; what the source was imported to before stays in use, and it is tried again when the source, its import settings or a file beside it changes. Of two sources that cook to one name, such as `coin.gltf` and `coin.glb`, the first keeps it, and the Log says to rename one. A copy made together with its `.meta`, as when you copy a folder, becomes an asset of its own with the original's settings and labels, and the Log names both; the original keeps its identity and whatever uses it (`engine_integration_editor_asset_copies`). The editor tells the two apart by what was in the project when it last looked, which it keeps in the project's per-user data directory (`engine_unit_asset_identification_copies`). A copied material or scene still names what the original names. When neither file was known before, as after a merge, both keep the identity they share: the Log names them, neither is cooked over the other's files, and once the copy's `.meta` is deleted, Refresh makes it an asset of its own. A folder that cannot be read is named in the Log and left as it is, and everything beside it is imported (`engine_unit_project_assets`). Nothing is imported by itself while the scene plays. Opening a project imports what in it never was, and what changed while it was closed.

A file moved or renamed outside the editor together with its `.meta` keeps its identity, even when files took one another's names: what references it still finds it, and what the editor has open, selected or listed follows it, unsaved changes included (`engine_unit_project_assets`, `engine_integration_editor_outside_move`). Save writes such a file where it is now, even before the editor has noticed that it moved. A model renamed there keeps what it was cooked to under the old name, also when it is cooked again, until the editor renames both. One renamed together with everything it was cooked to stays whole: each of those files is still the asset it was, at once, also one the rename left out, and the editor cooks the model again by itself, which gives that one the new name too. A material or prefab of your own that already had one of the new names stays yours (`engine_integration_editor_asset_import`, `engine_integration_asset_packer_renamed_source`, `engine_integration_asset_packer_renamed_set`). A new model may take the old name then: it is an asset of its own, and neither one's cook touches the other's files. What names a file by its path, as a scene names a script, is rewritten only by the editor's own **Move To...** and **Rename...**, below.

When a file is deleted there that a scene, prefab, material or animation controller uses, what was loaded from it stays in use while the project is open, and the Log says once that it is gone, naming a document that uses it and how many more do (`engine_integration_editor_outside_move`). It says the same of a mesh or a material that a model no longer makes, as soon as the model was cooked again (`engine_integration_editor_asset_import`).

`asset_refresh` takes the folder in for an agent, prints what it found, with the copies it gave an identity of their own and the assets that are gone and still used, and returns how many sources are left to import, and `asset_import_status` returns `importing`, `paused`, `no_packer` or `idle`, with the counts and why each source that failed did. `asset_packer --init-meta <folder>` writes the missing `.meta` files from the command line (`engine_unit_asset_identification`).

Selecting a model source also lists its Contents in the Inspector: every mesh and primitive the file holds beside the cooked `.mesh` the cook made of it, or "Not imported", with its material and the reason on hover, and the model prefab. The cook records this in the primary output's `.cookmeta` for a source of more than one primitive (`engine_integration_asset_packer_source_contents`, `engine_unit_source_contents`), since the editor cannot read a model format itself; it is read once per selection, and `import_contents <path>` prints it for an agent (`engine_unit_editor_import_contents`).

Selecting a mesh, texture or sound source shows its Import Settings in the Inspector, saved to the source's `.meta` as they are edited, as Unity's importer inspector does. The asset has them, and what names it finds it, when the project is next opened (`engine_integration_editor_import_restart`). A mesh's (mesh and primitive index, scale, up axis, generated normals, and Import All Primitives) are part of its cook, and its Reimport button cooks it again with them at once, as the editor does by itself when it next looks for changed files: it runs the asset packer it ships beside itself (or the one `ENGINE_ASSET_PACKER` names) in the background, a mesh in use reloads once the cook's stamp changes, and a cook that fails leaves the mesh in use as it was and shows the packer's message. A material or prefab a cook made is yours once you change it: later cooks keep your file, and the Log says so when the source has another one for it (`engine_integration_editor_reimport`). A source cooked for the first time is in the catalog as soon as its cook succeeds, so it can be placed without reopening the project. A `.surface` has the same Reimport button; the packer compiles it with the shader compiler the build puts beside it, in `shader_tools/`, and an editor built without one (`ENGINE_BGFX_SHADERC=OFF`) refuses the cook and says so (`engine_unit_editor_assets_panel`, `engine_integration_editor_surface_cook`). `asset_reimport <path>` queues the same cook for an agent and returns a job id, and `asset_reimport_status <job>` returns `queued`, `running`, `succeeded` or `failed` with the packer's output (`engine_integration_editor_reimport`). A cooked mesh in use also reloads when a command-line cook changes its stamp (`engine_integration_pipeline_mesh_hot_reload`). `asset_packer --move <from> <to>` moves a source to another folder with its `.meta`, its thumbnails and everything cooked from it, or a folder whole, so references by GUID still resolve and the next cook is skipped as up to date. Given a new name in the same folder, it renames a source instead: the source, its `.meta` and its thumbnails take the name, and since the cooked outputs are named after the source, it cooks the source again under the new name, each output keeping its identity, and a material or prefab you changed keeping your version, before removing the old cooked set; a rename whose cook fails leaves the source and its cooked set as they were, and one that changes the extension, or moves and renames at once, is refused. A source's parts with no `.meta` of their own, such as the `.bin` a glTF reads, move with it, and it refuses, changing nothing, a move that would part a source from a file it reads that has its own `.meta` (`engine_integration_asset_packer_move`, decision 0031). A `.surface` moves with its cooked set from `bgfx/cooked/` beside it, its stamp naming the engine shaders again from the new folder, so it is up to date where it lands; renaming one cooks it again, which on the command line needs the toolchain flags its cook takes passed to `--move` (`engine_integration_asset_packer_surface`). In the editor, an asset's or folder's **Move To...**, which lists the project's folders to choose from, and **Rename...** in the Assets panel, or `asset_move <from> <to>` for an agent, run that move or rename and keep every moved asset's id for the session, so a placed mesh keeps serving and a reimport at its new path reaches it (`engine_integration_editor_asset_rename` for a rename). A material keeps drawing through a surface moved or renamed there, and follows each later cook of it at its new path (`engine_integration_editor_surface_gpu`). A move waits for a reimport that is running, and one still queued cooks the source where the move put it (`engine_integration_editor_surface_cook`). The scenes, prefabs, materials and controllers that name a moved script, controller or clip by its path, and the project file's scenes and main script, are rewritten to the new path with every other byte kept; an open scene that names one is saved first if it has unsaved changes and reopened after, and a move that cannot write a document puts everything back. Lua code that names a path is not rewritten (`engine_integration_editor_asset_move`, `engine_unit_asset_references`). An open material, Particle System or Post Profile stays open with its unsaved changes and saves to the moved file, and the selection, the Assets panel's folders and Recent Scenes follow the move (`engine_integration_editor_open_asset_move`). A texture's are applied when it loads: Color Space (Auto leaves it to the material slot, sRGB for base colour and emissive and linear for data maps; sRGB or Linear says what the file holds whatever samples it), Generate Mip Maps, Filter (Linear, or Nearest for pixel art) and Wrap (Repeat or Clamp). Editing them reloads the texture (`engine_unit_texture_loader_handles`, `engine_unit_editor_import_settings`). The `r_anisotropic_filtering` cvar, off by default, samples every mipmapped, non-nearest content texture anisotropically at the device's highest level, so a floor seen at a grazing angle stays sharp; it applies to textures loaded after it changes (`engine_unit_texture_loader_handles`, `engine_unit_render_device_bgfx`). A sound's are applied when `load_sound` decodes it: Sample Rate (Preserve keeps the file's, or 8,000 to 192,000 Hz resamples it) and Force To Mono, each shrinking the memory the decoded sound holds; they take effect the next time the sound loads, and `play_music` streams the file as it is (`engine_unit_audio_import_settings`). Selecting a folder shows the settings it sets for every asset below it, one block per type, each switched on by its Mesh, Texture or Audio Settings switch; an asset with no block of its own takes the nearest enclosing folder's, up to the project root, and its Import Settings say which folder they come from. Editing them gives the asset its own block, whole, and Revert to Inherited drops it again. A folder edit reloads the textures, and recooks the meshes, it configures (`engine_unit_import_settings_resolve`, `engine_unit_editor_import_settings`, `engine_integration_asset_packer_folder_settings`). Other asset types have no import settings yet.

The runtime mounts the open project's content root at `assets/` and the engine's own content from `engine_assets/` at `engine/` (`EngineConfig::assetRoot` and `engineRoot`). `engine::open_project` sets the content root from the project document. A project's packages, the add-ons it depends on (Unity's packages, Godot's addons), are listed in its `.project` document as `"dependencies": [{"name": "ui_kit", "source": "packages/ui_kit"}]`; each lives in the project's `packages/<name>/` folder, is mounted at `packages/<name>/` and catalogued like the project's own content, so its assets are referenced and its scripts loaded by those paths (`engine_integration_project_open`). A package asset that claims another's identity is reported by path at startup (`engine_unit_asset_catalog`). The Assets panel does not list packages yet (#759). The engine's content is found through `ENGINE_ROOT`, then beside the executable (for a macOS `.app`, inside the bundle and then beside it; `engine_unit_app_content`), then in the working directory, unless the config names it; Building the editor or the player copies it, with its cooked shaders, and the sample project into the build output, and building the editor builds the packer and shader compiler it cooks with, so an IDE that builds only its launch target still gets them (`cmake_configure_engine_editor_app_builds_its_content`); a file deleted from either source is removed from its copy by the next build, while a file only the copy holds, such as one the editor saved there, is kept (`cmake_configure_sync_tree_removes_deleted_files`); bootstrap refuses an engine root that is not there and names where it looked.

For mesh conversion, build and run `asset_packer`:

```powershell
cmake --build build --target asset_packer
build\asset_packer.exe <input.gltf|input.glb> <output.mesh>
```

Tool behavior:

- Cooks a source through the importer that claims its asset type
  (`tools/asset_packer/importer.h`): glTF to mesh, and a texture's
  browser thumbnail. A source of a type no importer cooks is refused by
  name (`engine_integration_asset_packer_unclaimed_source`). Each importer
  names the import settings that change its cooked bytes and a logic
  revision; both enter the cook key, so changing either recooks
- Deterministic cook: identical inputs produce byte-identical outputs
- Imports one primitive of one glTF mesh per `.mesh` (chosen by
  `importSettings.meshIndex` and `primitiveIndex` in the source's `.meta`,
  mesh 0 primitive 0 by default), plus skeletons and animation clips.
  Under `importAllPrimitives` (Import All Primitives in the Inspector,
  on unless a `.meta` switches it off, as Unity and Godot import a whole
  model) it cooks every other primitive too, each to
  `<source>.<mesh>_<primitive>.mesh` beside the selected one as a
  sub-asset whose local id stays the same across cooks; turning it off
  retires them (`engine_integration_asset_packer_all_primitives`), and a
  cook then names on stderr every primitive it leaves out
  (`engine_integration_asset_packer_uncooked_primitives`). It also writes
  `<source>.prefab`, the model prefab: a root named after the file with
  each node under it as an entity holding its name and local transform
  (turned and scaled as the meshes are), a node's one primitive on the
  node itself or one child per primitive, each naming its cooked mesh and
  its glTF material's base colour, metallic, roughness and blended alpha;
  skin joints are left out, since a skinned mesh animates through its
  `.skel`. The prefab is a sub-asset of the source, identified by the cook
  stamp rather than a sidecar (`engine_integration_asset_packer_model_prefab`,
  `engine_unit_asset_catalog_cooked_documents`)
- Writes `.mesh`, `.cookmeta`, `.cookstamp` and a collision `.hull`, plus
  `.skel` and `<clip>.anim` for rigged input and the model `.prefab` under
  `importAllPrimitives`. A mesh carries its primitive's position, normal,
  UVs and skin, and its second UV set (`TEXCOORD_1`) and vertex colours
  (`COLOR_0`, RGB given alpha 1) when the source has them. Vertex colours
  multiply the material's base colour and alpha, as glTF's do, whether
  the surface draws forward or into the G-buffer, and a mesh without
  them draws as before (`engine_integration_vertex_colour_gpu`). A
  material's texture slot samples the second UV set when the material
  says so (`{"texture": "<guid>", "uvSet": 1}` in place of the plain
  reference, the material editor's UV Set row), on either path, and a mesh
  with one set samples the first (`engine_unit_material_texture_uv`,
  `engine_integration_texture_uv_set_gpu`). A mesh without UVs shows one
  colour of a texture all over. The built-in shapes have UVs: the whole
  image lies on each face of the cube, once around the sphere, the capsule
  and the side of the cylinder, and once across the plane, and the
  material's tiling repeats it (`engine_unit_mesh_tex_coords`,
  `engine_integration_shape_textures_gpu`). The
  format
  (`core/include/engine/core/mesh_asset.h`) is v1 to v3 for what those hold and v4, with a
  table of sections each naming a material slot, for the rest
  (`engine_unit_mesh_streams_cook`, `engine_unit_mesh_asset_layout`,
  `engine_unit_mesh_loader`). Each section draws on its own, with its
  slot's material: slot 0 is the Mesh component's, and a Material Slots
  component (Add Component > Rendering) names slots 1 to 15, an empty one
  drawing with slot 0's (`engine_integration_render_prep_mesh_sections`,
  `engine_unit_mesh_section_draw`, `engine_unit_material_slots_codec`).
  With `primitivesAsSections` (Primitives As Sections in the Inspector) a
  cook takes the whole selected glTF mesh instead of one primitive: its
  primitives become one mesh's sections in order, the vertices taking
  every stream any of them has (a primitive without UVs gets zeros, one
  without colours white), and a section's slot numbers its glTF material
  among the mesh's distinct ones as they first appear. Each of those glTF
  materials cooks to `<source>.<material>.mat`, written by the
  renderer's own material writer: its factors (the spec's defaults where
  it gives none), emissive strength, alpha mode, unlit shading and base
  colour texture transform, and each texture named by its image's
  `.meta`, on the UV set its `texCoord` names (`TEXCOORD_0` or `_1`); an
  embedded image, or one not imported, is named on stderr and left out
  (`engine_unit_gltf_material_cook`). Under
  `importAllPrimitives` too, every other mesh cooks the same way to
  `<source>.<mesh>.mesh`, and the model prefab gives a node one entity
  for its mesh, its Mesh component naming slot 0's material and a
  Material Slots component the rest. Placed, that one entity draws each
  section with its own material, lit or unlit
  (`engine_unit_mesh_sections_cook`,
  `engine_integration_asset_packer_mesh_sections`,
  `engine_integration_asset_packer_model_prefab`,
  `engine_integration_multi_material_model_gpu`)
- Never writes over or removes a material or prefab its author changed. A
  cook signs each one it writes with a hash of its text, the `cookedHash`
  the file ends in, and replaces or retires one only while that holds, or
  while the file holds what the stamp, or the `.cookjournal` a cook that
  did not finish leaves beside it, says a cook wrote. A changed one stays
  the model's, through moves and renames too, and so does one saved while a
  cook runs, unless in the instant the cook replaces it. To take the
  source's again, undo the change or delete the file, and cook again
  (`engine_unit_document_mark`, `engine_unit_cooked_documents`). A material
  or prefab the stamp does not list that has a `.meta` of its own is an
  asset of its own, so the cook leaves it be, names that material in the
  model prefab, and writes its own once the path is free. The packer prints
  which files it kept, as a warning the first time the source has another
  for one. A mesh loads whatever its material files hold, or without them
  (`engine_integration_asset_packer_authored_documents`)
- Cooks an authored surface: a `.surface` file is a shading fragment
  written to the contract in `engine_assets/shaders/bgfx/surface.sh` (how
  a surface answers one light and what it shows where none reaches it, or
  that it is unlit). `asset_packer shaders/x.surface
  shaders/bgfx/cooked/x.surface.index --shaderc <path> --shader-include
  <bgfx src> --engine-shaders engine_assets/shaders/bgfx [--profiles
  <csv>]` compiles the forward pass around it, without and with the shadow
  and image-based sampling a device may lack the samplers for, in each
  profile, into `bgfx/cooked/` beside it, with an index recording the
  parameters it declares
  (`ENGINE_PARAM_FLOAT(u_name, 0.6);` and its two- to four-component
  siblings, and up to two textures, `ENGINE_PARAM_TEXTURE(s_ramp);`,
  which sample on units 5 and 6, the forward pass's free ones; surface.sh's
  contract). An edit to the forward pass, or to the
  profiles, recooks it; a malformed declaration fails the cook naming its
  line, and a surface that does not compile fails with the compiler's
  message, both keeping its previous binaries
  (`engine_unit_surface_parameters`,
  `engine_integration_asset_packer_surface`). A material that names the
  surface as its program (`"program": "<guid>"`, the material editor's
  Program row) draws through it, with its values for the surface's
  parameters under "parameters" (a texture asset for a texture, white
  when it names none: `engine_integration_surface_texture_gpu`), and in
  the editor a recook reaches the viewport without a restart
  (`engine_integration_authored_surface_gpu`), as does one of a surface
  the editor moved or renamed (`engine_integration_editor_surface_gpu`)
- Keys a cook to no host: the stamp reads `PLATFORM Any`, so a cook
  committed on one OS is up to date on every other, and
  `tools/check_asset_identity.py` fails a committed stamp keyed to a
  platform. `--platform <tag>` keys a target-specific cook
- Generates asset thumbnails: a mesh's again when the mesh or its import
  settings changed, whichever of the source's files that came from, and any
  again once it was deleted (`engine_unit_thumbnail_paths`,
  `engine_integration_asset_packer_thumbnail_settings`)
- Records in the cook stamp every file the cook read beside the source, so
  an edit to one forces a recook, and every image a glTF names that was not
  there, so the image forces one when it comes
  (`engine_integration_asset_packer_absent_image`). A cook that did not
  finish is run again even when the change it cooked for was undone
  (`engine_integration_asset_packer_authored_documents`)

## Engine contributor rules

The binding rules live in [`CLAUDE.md`](CLAUDE.md) — read it before
changing engine code. It is deliberately the only copy: a summary here
would drift from it, and a contributor following a looser restatement of a
safety rule is how the rule gets broken.

In outline, and not a substitute for reading it: C++23 with no exceptions
or RTTI, `std::expected` for new error paths, dependency flow strictly
downward, no heap allocation on hot paths, self-contained public headers,
authored data written through staged atomic replacement, and tests required
for any change to math, ECS, physics, renderer, or scripting behavior.

## Troubleshooting

- Configure fails finding SDL3:
	- Ensure internet access for first-time fetch, or install SDL3 CMake package config locally.
	- On Linux, SDL3 requires X11 extension dev headers that SDL2 treated as optional (Xcursor, Xi, Xtst, Xfixes, Xrandr, XScrnSaver); install them or configure the matching `SDL_X11_*` options off.
- Configure fails because Python is missing:
	- Install Python 3 and ensure it is available to CMake as `Python3_EXECUTABLE`.
- App starts but assets are missing:
	- Build from repository root; the build output holds the copied `engine_assets/` and `samples/island/` beside the editor.
- Shader or render issues:
	- Verify the shaderc cook ran (`ENGINE_BGFX_SHADERC=ON`) and the cooked binaries exist under `build/engine_assets/shaders/bgfx/cooked/`. When the renderer cannot build itself, the Scene and Game views say why in place of the image, naming the cooked folder it read (`engine_integration_renderer_backend_failure`).
	- A material that names a surface but draws physically based is waiting for the surface's cook. The Console's error names the file it looked for; Reimport the surface to cook it (`engine_unit_shader_load_report`).

## License

This project is licensed under the terms in `LICENSE`.

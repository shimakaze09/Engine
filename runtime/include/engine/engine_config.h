// What a run is configured with: the content mounts, the project and
// engine roots, the core, script and save limits, and the one active
// configuration runtime and editor systems read while the engine runs.
// Below the bootstrap that installs it, so those systems never include
// the bootstrap to read it.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/content/project_document.h"
#include "engine/core/bootstrap.h"
#include "engine/runtime/save_data.h"
#include "engine/scripting/script_limits.h"

namespace engine {

/// One content directory mounted beside the project's own: the virtual
/// prefix it answers to and the OS directory it reads.
struct ContentMount final {
  const char *mount = "";
  const char *root = "";
};

/// Most package mounts a configuration carries; the project document
/// refuses a list longer than this.
inline constexpr std::size_t kMaxPackageMounts = 16U;

/// Where the engine's own content lives when a config leaves engineRoot
/// empty (EngineConfig::engineRoot): the ENGINE_ROOT environment
/// variable, then engine_assets beside the executable or, for a macOS
/// bundle, beside the bundle (core::find_app_content_dir), then
/// engine_assets in the working directory. Staged into `out`; the last
/// candidate is returned even when it does not exist, so a caller that
/// mounts it refuses it with the path in its message.
const char *resolve_engine_root(char *out, std::size_t capacity) noexcept;

/// Describes app/runtime startup paths and core ownership.
struct EngineConfig final {
  core::CoreConfig core{};
  /// The game's content: mounted at `assetMount` from the OS directory
  /// `assetRoot`, and addressed as `assets/...` by every authored path.
  /// An empty `assetRoot` runs with no project, as the project hub does:
  /// only the engine's content is mounted, and no main script, startup
  /// scene or per-project data is used. Bootstrap refuses such a config
  /// if it still names a main script, a startup scene or an editor asset
  /// root (configure_without_project in engine/project.h clears them).
  const char *assetMount = "assets";
  const char *assetRoot = "assets";
  /// The project's .project document, absolute, when it was opened from
  /// one (open_project); empty otherwise.
  const char *projectFile = "";
  /// The engine's own content (shaders, fonts, the web shell, the
  /// bootstrap mesh): mounted at `engineMount` from the OS directory
  /// `engineRoot`, kept apart from any project's content as Unreal's
  /// Engine/Content is. A relative root resolves against the working
  /// directory. Empty (the default) finds it the way an installed engine
  /// is found, independent of where it was started: the ENGINE_ROOT
  /// environment variable, then engine_assets beside the executable (and
  /// beside a macOS .app bundle), then engine_assets in the working
  /// directory (resolve_engine_root). Bootstrap refuses a root that
  /// is not a directory.
  const char *engineMount = "engine";
  const char *engineRoot = "";
  /// The packages the project depends on, each mounted at its own prefix
  /// ("packages/<name>") from its own directory, catalogued like the
  /// project's content. open_project fills them; bootstrap refuses more
  /// than kMaxPackageMounts, a null table with a count, packages with no
  /// project, and a root that is not a directory.
  const ContentMount *packages = nullptr;
  std::size_t packageCount = 0U;
  const char *mainScriptPath = "assets/main.lua";
  const char *bootstrapMeshPath = "engine/triangle.mesh";
  const char *shaderRootPath = "engine/shaders";
  const char *editorScenePath = "assets/main.scene";
  const char *editorAssetRoot = "assets";
  /// Player mode: run the pure gameplay loop — the editor bridge
  /// is cleared at bootstrap and the renderer presents the scene straight
  /// to the back buffer. The app.player_mode cvar also enables it (the
  /// web share page's default, seeded through ENGINE_CVAR_app_player_mode).
  bool playerMode = false;
  /// The Lua sandbox limits the run starts with, applied before the VM is
  /// created: the instruction budget every script shares per frame and the
  /// allocator's byte cap, 0 unlimited for both. open_project sets them
  /// from the project's document.
  int scriptInstructionLimit = scripting::kDefaultInstructionLimit;
  std::size_t scriptMemoryLimitBytes = scripting::kDefaultMemoryLimit;
  /// The project's collision layer names and matrix, applied at bootstrap
  /// (runtime::project_collision_layers) and installed on the run's World.
  /// open_project sets them from the project's document.
  content::ProjectCollisionLayers collisionLayers{};
  /// The project's render layer names, applied at bootstrap
  /// (runtime::project_render_layers). open_project sets them from the
  /// project's document.
  content::ProjectRenderLayers renderLayers{};
  /// The largest save slot the game may write, in bytes, within [1,
  /// runtime::kSaveSlotCeilingBytes]; bootstrap refuses any other.
  /// open_project sets it from the project's "saves" setting.
  std::size_t saveSlotLimitBytes = runtime::kDefaultSaveSlotLimitBytes;
  /// Mix audio into no device; a headless platform forces this on, the
  /// way it forces the null render device.
  bool audioNullDevice = false;
};

/// Returns the active engine configuration for runtime/editor systems.
const EngineConfig &active_config() noexcept;
/// True when the active configuration runs a project: its asset root is
/// not empty.
bool has_open_project() noexcept;

} // namespace engine

// Declares the private editor session state (attached world, selection,
// play/gizmo/camera state, thumbnail cache) plus session lifecycle helpers
// shared by the editor panel translation units. Split out of editor.cpp
// (REVIEW_FINDINGS A3).

#pragma once

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "ImGuizmo.h"

#include <array>
#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "engine/content/project_document.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/editor/command_history.h"
#include "engine/editor/editor_camera.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/render_device.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/world.h"

#include "editor_asset_imports.h"
#include "editor_asset_index.h"
#include "editor_asset_move_prompt.h"
#include "editor_asset_refresh_state.h"
#include "editor_console_capture.h"
#include "editor_console_commands.h"
#include "editor_particle_edit.h"
#include "editor_post_profile_edit.h"
#include "editor_reimport.h"
#include "editor_scene_document_state.h"
#include "editor_view_drag.h"

namespace engine::editor {

/// Enumerates play state values used by the engine.
enum class PlayState : std::uint8_t { Stopped, Playing, Paused };

// Thumbnail cache: maps a file path to a device texture handle owned by
// the editor (created/destroyed through the engine-facing RenderDevice
// contract; the editor never touches GL types directly).
struct ThumbnailEntry final {
  char path[512] = {};
  renderer::DeviceTextureHandle texture{};
  int width = 0;
  int height = 0;
  /// The picture's state when it was loaded (load_thumbnail_texture).
  std::uint64_t state = 0U;
  /// Editor frame the entry was last drawn in; the least recent one not
  /// drawn this frame is evicted first.
  std::uint64_t lastUsedFrame = 0U;
};
/// Thumbnail cache slots. The cache is an LRU bounded by these slots and by
/// the texture bytes editor.thumbnail_cache_kb allows, so a folder larger
/// than either still shows every thumbnail it draws: an entry drawn this
/// frame is never evicted, and older ones make room.
constexpr std::size_t kMaxThumbnails = 1024U;

/// Bounded folder-navigation history for the content browser's back/forward
/// controls; in-session only (browser folder/filter identity itself is
/// what survives restart, through content_browser_state_load_once).
struct ContentBrowserNavHistory final {
  static constexpr std::size_t kMaxEntries = 32U;
  char entries[kMaxEntries][kMaxAssetIndexPath] = {};
  std::size_t count = 0U;
  std::size_t position = 0U;
};

/// Content-browser panel state: the active search/filter/folder request,
/// its change-driven match cache, and navigation history. Embedded in
/// EditorSession so panel draw code never owns per-frame filter state.
struct ContentBrowserState final {
  AssetFilterState filter{};
  /// Folders and assets as a grid of tiles, as Unity's Project window
  /// shows them by default; off, as a list of rows.
  bool gridView = true;
  AssetFilterCache filterCache{};
  AssetChildFolderCache childFolderCache{};
  ContentBrowserNavHistory navHistory{};
  bool persistedStateLoaded = false;
  /// The sources shown open, their parts after them, as Unity's Project
  /// window opens a model; the FNV-1a hashes of their OS paths, oldest
  /// first. In-session only; at capacity, opening one closes the oldest.
  static constexpr std::size_t kMaxExpandedSources = 64U;
  std::array<std::uint64_t, kMaxExpandedSources> expanded{};
  std::size_t expandedCount = 0U;
  /// The Move To prompt (editor_asset_move.h).
  AssetMovePrompt movePrompt{};
};

/// True when the source at `osPath` is shown open in the Assets panel.
bool content_browser_expanded(const ContentBrowserState &browser,
                              const char *osPath) noexcept;
/// Opens the source at `osPath` in the Assets panel, or closes it if open.
void content_browser_toggle_expanded(ContentBrowserState &browser,
                                     const char *osPath) noexcept;

/// Search text of the reference pickers. One popup is open at a time, so
/// one buffer per picker kind suffices; each is cleared when its popup
/// appears so no instance inherits another's search.
struct ReferencePickerState final {
  char entityQuery[128] = {};
  char assetQuery[128] = {};
  char pathQuery[128] = {};
};

/// Console panel view state: the filter, scrolling and the frozen entry
/// count while paused (the ring keeps recording underneath; the visible
/// list stops growing until Resume).
struct ConsolePanelState final {
  ConsoleFilter filter{};
  bool autoScroll = true;
  bool paused = false;
  bool collapseView = true;
  std::size_t pausedEntryCount = 0U;
  /// Set by the menu-bar status: the next frame shows the Console and
  /// brings it to the front.
  bool focusRequested = false;
  /// The command line under the log, the commands entered in it, and a
  /// request to put the keyboard in it on the next frame.
  char commandLine[kConsoleCommandCapacity] = {};
  ConsoleHistory history{};
  bool focusCommandLine = false;
  /// Set when a command runs: the next frame scrolls the log to its end,
  /// where the command's output lands.
  bool scrollToEnd = false;
};

/// A copy of the selection: an asset by its path, or entities in pick order
/// with the content epoch their handles are from.
struct SelectionCopy final {
  core::NothrowBuffer<runtime::Entity> entities{};
  std::uint32_t epoch = 0U;
  char assetPath[512] = {};
};

/// Inspector panel view state: the Add Component search text; what the
/// panel showed in its last frame, so another selection starts at its top;
/// and, for editor_inspector_subject.h, whether a field of it or a popup it
/// opened was in use then, that field's ImGui id (0 for a popup) and the
/// selection it was used with.
struct InspectorPanelState final {
  char addComponentFilter[64] = {};
  std::uint32_t shownKey = 0U;
  bool inUse = false;
  ImGuiID fieldInUse = 0U;
  SelectionCopy usedWith{};
};

/// Entities panel view state: the search over entity names, which lists
/// every matching entity flat while it holds text, as Unity's Hierarchy
/// search does; and the selection the tree last had in view, so that one
/// made anywhere else is brought into view once.
struct EntitiesPanelState final {
  char filter[64] = {};
  runtime::Entity shownSelection = runtime::kInvalidEntity;
};

/// One size of the layout, a docked side's, a floating window's or a
/// floating group's, as it is kept over changes of the UI scale.
struct LayoutSize final {
  /// The window's or the dock node's ImGui id.
  ImGuiID id = 0U;
  /// What it takes at a scale of 1, however little of it there was room for.
  ImVec2 atOne{};
  /// The middle a floating one stands about, wherever it had to be moved to
  /// fit.
  ImVec2 middle{};
  /// The size the last change gave it, and the corner it put a floating one
  /// at. Something with others the author has sized or moved since; nothing
  /// has the ones here at first.
  ImVec2 given{-1.0F, -1.0F};
  ImVec2 put{-FLT_MAX, -FLT_MAX};
};

/// The layout's sizes are pixels, so they are right at one UI scale: that
/// scale, which the layout file keeps beside them, and what the changes of it
/// remember (editor_panel_windows.h).
struct LayoutScaleState final {
  /// 0 until a layout is drawn, or one stored with its scale is read.
  float scale = 0.0F;
  ImVector<LayoutSize> sizes{};
};

/// Owns editor UI/session state for the currently attached runtime world.
/// Selection stores full generation-checked entity handles plus the world
/// content epoch they were captured under: scene loads commit by whole-world
/// assignment, which resets generations, so an epoch mismatch invalidates
/// every retained handle even when index+generation would appear to match.
/// The two viewport panels' window names.
inline constexpr const char *kSceneViewWindow = "Scene";
inline constexpr const char *kGameViewWindow = "Game";
/// The other docked panels' window names.
inline constexpr const char *kEntitiesWindow = "Entities";
inline constexpr const char *kInspectorWindow = "Inspector";
inline constexpr const char *kAssetsWindow = "Assets";
inline constexpr const char *kLogWindow = "Log";

/// The panels that dock around the views (editor_panel_windows.h holds
/// each one's name, place and console variable).
enum class EditorPanel : std::uint8_t {
  Scene,
  Game,
  Entities,
  Inspector,
  Assets,
  Log,
  Rendering,
  Profiler,
  Count,
};

struct EditorSession final {
  bool initialized = false;
  runtime::World *world = nullptr;
  runtime::Entity selectedEntity{};
  /// Every entity a World can hold can be selected at once: a box or
  /// shift selection over a scatter of foliage, props or coins never stops
  /// short of what the author picked.
  static constexpr std::size_t kMaxSelectedEntities =
      runtime::World::kMaxEntities;
  /// Members in pick order; the last is the primary.
  std::array<runtime::Entity, kMaxSelectedEntities> selectedEntities =
      std::array<runtime::Entity, kMaxSelectedEntities>();
  /// Position + 1 of the member at each entity index (0 = not a member),
  /// so a membership test is one lookup however large the selection.
  std::array<std::uint32_t, kMaxSelectedEntities> selectedSlotByIndex =
      std::array<std::uint32_t, kMaxSelectedEntities>();
  std::size_t selectedEntityCount = 0U;
  std::uint32_t selectionEpoch = 0U;
  PlayState playState = PlayState::Stopped;
  // Every play-state change since the runtime last drained, oldest
  // first. playState alone is the level and loses a Play/Stop pair that
  // happened between two drains; these are the edges, so the runtime
  // dispatches the session hooks of each one. Fixed capacity, because
  // the drain runs every frame and the author cannot out-click it: a
  // full queue drops the newest and says so once.
  static constexpr std::size_t kMaxPlayTransitions = 16U;
  std::array<runtime::PlayTransition, kMaxPlayTransitions> playTransitions{};
  std::size_t playTransitionHead = 0U;
  std::size_t playTransitionCount = 0U;
  // Set by the toolbar Step button while paused; the runtime consumes it
  // through the editor bridge to simulate exactly one fixed step.
  bool stepRequested = false;
  // Explicit opt-in: while Playing/Paused, on lets the
  // Inspector write straight to the running world through editor_live_edit
  // instead of showing runtime values read-only. Never implies undo --
  // live edits stay outside command history regardless of this flag.
  bool liveEditEnabled = false;
  std::unique_ptr<char[]> playSnapshotBuffer{};
  std::size_t playSnapshotSize = 0U;
  bool hasPlaySnapshot = false;
  // World the Play snapshot was captured from; Stop refuses to restore
  // into any other world.
  const runtime::World *playSnapshotWorld = nullptr;
  bool worldRestoreFailed = false;
  // Stop was recorded and the pre-play restore is owed: the pipeline
  // finishes it (finish_play_stop, through the bridge) right after the
  // session's end hooks run, so they see the world the session ended in.
  bool playStopPending = false;
  // One-shot editor.autoplay latch: session-scoped so a
  // second editor session in one process autoplays again.
  bool autoplayConsumed = false;
  EditorCamera editorCamera{};
  ImGuizmo::OPERATION gizmoOp = ImGuizmo::TRANSLATE;
  // Move and rotate handles follow the world axes when set, the entity's
  // own axes otherwise. Scale always uses the entity's axes: a scale along
  // a world axis would shear a rotated entity. A saved preference.
  bool gizmoWorldSpace = false;
  // The Scene view's reference grid (editor_grid.h). A saved preference.
  bool showGrid = true;
  // The UI scale: the platform's content scale times the editor.ui_scale
  // cvar, as the frame being drawn was begun. The font and the style are
  // sized at it; every other pixel size goes through editor_px.
  float uiScale = 1.0F;
  LayoutScaleState layoutScale{};
  // The Scene view's light and camera icon size, a multiple of the UI
  // scale's (scene_icon_metrics). A saved preference.
  float iconScale = 1.0F;
  // The Scene view's camera drag (editor_view_drag.h). While it flies --
  // the right button held -- WASD/QE move the camera (fly_editor_camera),
  // so the shortcut dispatcher stands down and W stays a move, not the
  // Move tool.
  ViewDragState sceneDrag{};
  // The platform's relative mouse motion since the last editor frame,
  // which a captured drag reads because the held cursor does not move,
  // and a lost window focus the drag has not yet ended on.
  float sceneMouseDeltaX = 0.0F;
  float sceneMouseDeltaY = 0.0F;
  bool sceneFocusLost = false;
  // A left press over the Scene view that may become a pick on release
  // (editor_scene_query.h), where it went down, and where the last pick
  // was made, so a click on the same spot can walk through what overlaps.
  bool scenePressPending = false;
  ImVec2 scenePressPos{};
  // What the Scene view's menu, opened by a right click, acts on: the
  // entity under the cursor (kInvalidEntity over empty space) and the
  // ground point a creation goes to.
  runtime::Entity sceneMenuEntity = runtime::kInvalidEntity;
  bool sceneMenuHasGround = false;
  math::Vec3 sceneMenuGround{};
  bool hasLastPick = false;
  ImVec2 lastPickPos{};
  bool snapEnabled = false;
  float snapStep = 0.5F;
  float snapAngleDegrees = 15.0F;
  CommandHistory commandHistory{};
  char selectedAssetPath[512] = {};
  std::array<ThumbnailEntry, kMaxThumbnails> thumbnailCache =
      std::array<ThumbnailEntry, kMaxThumbnails>();
  std::size_t thumbnailCount = 0U;
  /// Texture bytes the cached thumbnails hold.
  std::size_t thumbnailBytes = 0U;
  /// Advanced once per editor frame (advance_thumbnail_frame).
  std::uint64_t thumbnailFrame = 1U;
  // Screen rect of the Scene panel's image, recorded each frame by the
  // Scene panel for its drop ray and gizmo.
  ImVec2 sceneViewportScreenPos{};
  ImVec2 sceneViewportScreenSize{};
  // Where the stats overlay's corner goes over that image, clear of the
  // view's tools.
  ImVec2 sceneStatsPos{};
  // The Scene view as the pipeline reads it next frame: whether its panel
  // was shown, and its image size in pixels.
  bool sceneViewShown = false;
  int sceneViewPixelWidth = 0;
  int sceneViewPixelHeight = 0;
  // The Game panel: whether it was shown, focused and hovered last frame
  // (game input follows focus), and its image's screen rect, where the
  // in-game overlays anchor.
  bool gameViewShown = true;
  /// Counts document switches (New, Open, a world rebind). A persistent
  /// id names an entity only within one document, so a clipboard compares
  /// generations before carrying entity references across.
  std::uint64_t documentGeneration = 0U;
  bool gameViewFocused = false;
  bool gameViewHovered = false;
  ImVec2 gameViewScreenPos{};
  ImVec2 gameViewScreenSize{};
  // The window name of a panel to bring to the front on the next frame,
  // with the focus: the Game view on Play, so input reaches the game, the
  // Scene view on Stop, and a panel just opened.
  const char *pendingViewFocus = nullptr;
  // Window > Reset Layout: the next frame builds the default layout again.
  bool layoutResetRequested = false;
  /// The docked panel an edit command belongs to: the one that last had
  /// focus, so opening a menu or clicking the toolbar does not change
  /// which panel Copy, Paste, Duplicate or Delete act in. Scene until one
  /// is focused.
  EditorPanel lastFocusedPanel = EditorPanel::Scene;
  char lastAppliedWindowTitle[640] = {};
  /// The open project's name, as its document gives it (or its file's
  /// stem when the document cannot be read); empty without a project. Read
  /// once at startup, since opening another project restarts the editor.
  char projectName[content::kProjectNameCapacity] = {};
  /// The loading stage last presented while the project opened, and how
  /// many of the editor's first frames still draw the loading screen over
  /// themselves (editor_loading_screen.h): ImGui shows a window only from
  /// its second frame, so the screen stays until the panels are drawn.
  runtime::LoadingStage loadingStage = runtime::LoadingStage::Audio;
  std::uint8_t loadingOverlayFrames = 0U;
  SceneDocumentState document{};
  ContentBrowserState contentBrowser{};
  ReferencePickerState pickers{};
  ConsolePanelState console{};
  InspectorPanelState inspector{};
  EntitiesPanelState entities{};
  /// The Particle System Editor's document (editor_particle_edit.h).
  ParticleEditorState particleEditor{};
  /// The Post Profile Editor's document (editor_post_profile_edit.h).
  PostProfileEditorState postProfileEditor{};
  /// Runs of the asset packer, waiting and running (editor_reimport.h).
  ReimportQueue reimport{};
  /// First cooks and pictures of sources new to the project
  /// (editor_asset_imports.h).
  AssetImports imports{};
  /// When the asset folder is looked at for changes made outside the editor
  /// (editor_asset_refresh.h).
  AssetRefreshState assetRefresh{};
};

/// Returns every piece of session state that outlives a world to its
/// defaults: the asset index, the layout latches and the panel view
/// state above. shutdown_editor runs it; it needs no window or ImGui
/// context, so a headless test can drive it.
void reset_editor_session_residue() noexcept;

constexpr const char *kTransformTypeName = "engine::runtime::Transform";
constexpr const char *kRigidBodyTypeName = "engine::runtime::RigidBody";
constexpr const char *kColliderTypeName = "engine::runtime::Collider";
constexpr const char *kNameTypeName = "engine::runtime::NameComponent";
constexpr const char *kLightTypeName = "engine::runtime::LightComponent";
constexpr const char *kReflectionProbeTypeName =
    "engine::runtime::ReflectionProbeComponent";
constexpr const char *kFoliagePatchTypeName =
    "engine::runtime::FoliagePatchComponent";
constexpr const char *kPointLightTypeName =
    "engine::runtime::PointLightComponent";
constexpr const char *kSpotLightTypeName =
    "engine::runtime::SpotLightComponent";
constexpr const char *kSpringArmTypeName =
    "engine::runtime::SpringArmComponent";
constexpr const char *kCharacterControllerTypeName =
    "engine::runtime::CharacterControllerComponent";
constexpr const char *kNavAgentTypeName = "engine::runtime::NavAgentComponent";
constexpr const char *kAudioSourceTypeName =
    "engine::runtime::AudioSourceComponent";
constexpr const char *kParticleEmitterTypeName =
    "engine::runtime::ParticleEmitterComponent";
constexpr const char *kSceneCaptureTypeName =
    "engine::runtime::SceneCaptureComponent";
constexpr const char *kCameraTypeName = "engine::runtime::CameraComponent";
constexpr const char *kPostVolumeTypeName =
    "engine::runtime::PostVolumeComponent";
constexpr const char *kDecalTypeName = "engine::runtime::DecalComponent";
constexpr const char *kMeshScatterTypeName =
    "engine::runtime::MeshScatterComponent";
constexpr const char *kFogTypeName = "engine::runtime::FogComponent";
constexpr const char *kTransformSectionLabel = "Transform";
constexpr const char *kRigidBodySectionLabel = "RigidBody";
constexpr const char *kColliderSectionLabel = "Collider";
constexpr const char *kMeshSectionLabel = "MeshComponent";
constexpr const char *kFoliagePatchSectionLabel = "FoliagePatchComponent";
constexpr const char *kLightSectionLabel = "LightComponent";
constexpr const char *kReflectionProbeSectionLabel = "ReflectionProbeComponent";
constexpr const char *kPointLightSectionLabel = "PointLightComponent";
constexpr const char *kSpotLightSectionLabel = "SpotLightComponent";
constexpr const char *kSpringArmSectionLabel = "SpringArmComponent";
constexpr const char *kSceneCaptureSectionLabel = "SceneCaptureComponent";
constexpr const char *kScriptSectionLabel = "ScriptComponent";
constexpr const char *kAnimationSectionLabel = "AnimationComponent";

/// Returns the process-wide editor session state.
EditorSession &editor_session() noexcept;

/// `pixels` at a UI scale of 1, scaled to the editor's UI scale. Every
/// pixel size a panel lays out with goes through this, so layouts keep
/// their proportions as the font grows.
inline float editor_px(float pixels) noexcept {
  return pixels * editor_session().uiScale;
}

/// True when the exact entity handle is in the multi-selection and the
/// selection still belongs to the attached world's current content epoch.
bool is_entity_selected(runtime::Entity entity) noexcept;
/// Selects an entity: replaces the selection, or toggles membership when
/// additive (Ctrl-click). The primary selection follows the last pick and
/// is always a member of the retained set; a pick that would grow the set
/// past kMaxSelectedEntities is refused whole (set and primary unchanged)
/// with a console warning, so the Inspector's bulk target set and the
/// gizmo target can never diverge.
void select_entity(runtime::Entity entity, bool additive) noexcept;
/// Clears the multi-selection and the primary selection.
void clear_entity_selection() noexcept;
/// Makes the asset or folder at `osPath` the selection, which the
/// Inspector then shows. As in Unity the selection is one: choosing an
/// asset clears the entity selection, and select_entity clears the asset.
/// Null or "" clears the asset selection. A path longer than
/// selectedAssetPath holds selects nothing, with a Warning, rather than a
/// truncated path naming another asset.
void select_asset(const char *osPath) noexcept;
/// Returns the validated primary selection: kInvalidEntity (after clearing
/// the stale state) unless the handle is alive in the attached world under
/// the epoch the selection was captured in.
runtime::Entity selected_entity() noexcept;
/// Drops selection entries whose entity died or whose world content epoch
/// changed (scene load / world restore reset generations).
void prune_entity_selection() noexcept;
/// True when retained selection handles may still be dereferenced: the
/// world is attached and its content epoch matches the capture epoch.
bool selection_epoch_valid() noexcept;
/// Returns the configured editor scene path ("" when unset).
const char *editor_scene_path() noexcept;
/// Returns the configured editor asset browser root ("" when unset).
const char *editor_asset_root() noexcept;

/// The texture a decoded RGBA8 thumbnail is uploaded as: a single level,
/// sampled linearly and clamped. A thumbnail is drawn smaller than it is
/// stored (20 and 64 px rows), so a mip chain would be sampled -- and a
/// chain the backend cannot generate stays empty, which drew the
/// thumbnails black.
renderer::TextureDesc thumbnail_texture_desc(int width, int height,
                                             const void *pixels) noexcept;
/// Loads (and caches) the thumbnail texture for an asset path through the
/// renderer's RenderDevice; invalid handle on miss, or when every cached
/// thumbnail is drawn this frame and none can make room (logged once).
/// `state` stands for the picture's file (AssetIndexEntry::pictureState): one
/// cached under another is loaded again, unless this frame draws it already,
/// and then the next frame does.
renderer::DeviceTextureHandle
load_thumbnail_texture(const char *assetPath,
                       std::uint64_t state = 0U) noexcept;
/// Releases cached thumbnail textures owned by the editor through the
/// renderer's RenderDevice.
void clear_thumbnail_cache() noexcept;
/// Marks the start of an editor frame for the thumbnail cache's LRU.
void advance_thumbnail_frame() noexcept;
/// Registers editor.thumbnail_cache_kb, the cache's texture-byte budget.
void register_thumbnail_cache_cvars() noexcept;
/// ImGui image id for a device texture. The editor's ImGui backend renders
/// with the same graphics device, so this is the one sanctioned use of the
/// device's native texture id; 0 when the handle is stale or no device.
std::uint64_t imgui_texture_id(renderer::DeviceTextureHandle texture) noexcept;

/// The picture `entry` shows in the Assets panel and the Inspector, as an
/// ImGui image id: its own thumbnail, or its cooked mesh's for a model
/// without one; 0 when it has neither.
std::uint64_t asset_picture(const AssetIndexEntry &entry) noexcept;

/// Loads the open project's content-browser state (last-used folder and
/// type mask) once per project; no-op after the first call, with no
/// project open, or when none was ever saved (defaults stand: the asset
/// root, every type shown). The folder is stored relative to the asset
/// root and restored only if it is still a folder inside it; otherwise
/// the browser starts at the root, with an Info line.
void content_browser_state_load_once() noexcept;
/// Persists the current folder, relative to the asset root, and type mask
/// to the open project's per-user data directory (or the test override
/// directory, when set).
void content_browser_state_persist() noexcept;
/// Returns the browser to its defaults and re-arms the load, so the next
/// project opened reads its own state; the editor's session reset runs it.
void content_browser_state_reset() noexcept;
/// Test-only override for the content-browser state persistence directory;
/// an empty string restores the open project's data directory.
void content_browser_state_set_directory_override_for_tests(
    const char *directory) noexcept;

/// Test-only switch: when set, the next initialize_editor call fails at
/// the ImGui backend step — after console capture and the other early
/// resources are acquired — so headless tests can drive the acquisition
/// rollback a real windowed backend failure reaches.
void editor_set_initialize_failure_for_tests(bool fail) noexcept;

/// Navigates the content browser to `folder` ("" or the index root's own
/// path is the root), recording history so back/forward can retrace it,
/// ends any search so the folder's own contents show, and persists the new
/// folder. Where the browser already is in `folder`, only the search ends.
void content_browser_navigate(const char *folder) noexcept;
/// Shows `entry` in the Assets panel and the Inspector, as Unity's Ping and
/// Unreal's Browse to Asset do: goes to the folder it is in, ending any
/// search, lets its type past the type filter, opens the source it is a
/// part of, and selects it.
void content_browser_reveal(const AssetIndexEntry &entry) noexcept;
/// True when a back-navigation step is available.
bool content_browser_can_go_back() noexcept;
/// True when a forward-navigation step is available.
bool content_browser_can_go_forward() noexcept;
/// Steps the navigation history back one folder, ending any search; no-op
/// when unavailable.
void content_browser_go_back() noexcept;
/// Steps the navigation history forward one folder, ending any search;
/// no-op when unavailable.
void content_browser_go_forward() noexcept;

/// True when the attached world is the author's scene and accepts edits:
/// stopped, with the scene restored since the last Play.
bool world_is_editable() noexcept;
/// True when the attached world can run a scene load right now, or be
/// saved under a new name: world_is_editable, or the restore has failed.
bool world_can_load_scene() noexcept;
/// Whether the game has the keyboard: in play, with the Game view focused
/// and no text field taking typing. Editor shortcuts stay off meanwhile.
bool game_owns_keyboard() noexcept;
/// The quit guard a window close runs: stops play, then true when the
/// editor may quit now, or false when the unsaved-changes prompt was armed
/// and the quit waits on it.
bool editor_handle_quit_request() noexcept;
/// Returns whether the default scene file is available on disk.
bool default_scene_file_exists() noexcept;

/// Draws the ids of entities authored in `world` from a stream seeded with
/// OS entropy, so two authors adding to one scene on separate branches do
/// not take the same id (a play session draws sequentially meanwhile).
void use_authoring_ids(runtime::World *world) noexcept;
/// Serializes the current world so Stop can restore the pre-play state.
bool capture_play_snapshot() noexcept;
} // namespace engine::editor

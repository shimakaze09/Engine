// Implements editor behavior for the Engine editor tool.

#include "engine/editor/editor.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include <SDL3/SDL.h>

// The editor's ImGui renderer is the bgfx backend (bgfx is the engine's
// only render backend); the stock SDL3 platform backend is
// shared with it.
#include "imgui_impl_bgfx.h"
#include "backends/imgui_impl_sdl3.h"
#include "imgui.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <vector>

#include "engine/core/cvar.h"
#include "engine/core/engine_stats.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/platform_event.h"
#include "engine/core/mem_tracker.h"
#include "engine/core/profiler.h"
#include "engine/core/reflect.h"
#include "engine/engine.h"
#include "engine/editor/editor_camera.h"
#include "engine/math/transform.h"
#include "engine/math/vec2.h"
#include "engine/math/vec4.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include "ImGuizmo.h"

#include "engine/editor/command_history.h"

#include "editor_action_commands.h"
#include "editor_scene_view_commands.h"
#include "editor_agent_edits.h"
#include "editor_agent_scene.h"
#include "editor_audio_preview.h"
#include "editor_loading_screen.h"
#include "editor_autosave.h"
#include "editor_commands.h"
#include "editor_window_frame.h"
#include "editor_console_capture.h"
#include "editor_entity_rename.h"
#include "editor_theme.h"
#include "editor_chrome.h"
#include "editor_frame_history.h"
#include "editor_import_contents.h"
#include "editor_selection_commands.h"
#include "editor_layout.h"
#include "editor_look.h"
#include "editor_material_edit.h"
#include "editor_menu_keys.h"
#include "editor_panels_assets.h"
#include "editor_panels_console.h"
#include "editor_panels_diagnostics.h"
#include "editor_panels_inspector.h"
#include "editor_panels_entities.h"
#include "editor_panel_frame.h"
#include "editor_panel_windows.h"
#include "editor_panels_material.h"
#include "editor_panels_particle.h"
#include "editor_panels_post_profile.h"
#include "editor_panels_rendering.h"
#include "editor_panels_viewport.h"
#include "editor_asset_create.h"
#include "editor_asset_move.h"
#include "editor_asset_refresh.h"
#include "editor_play_mode.h"
#include "editor_play_recording.h"
#include "editor_preferences.h"
#include "editor_project_hub.h"
#include "editor_project_settings.h"
#include "editor_recovery.h"
#include "editor_scene_document.h"
#include "editor_scene_marks.h"
#include "editor_screenshot.h"
#include "editor_script_properties.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_startup_scene.h"

#if defined(ENGINE_TEST_HOOKS)
#include "editor_test_hooks.h"
#endif

namespace engine::editor {

namespace {

#if defined(ENGINE_TEST_HOOKS)
bool g_failBackendStep = false;

/// True while a suite asked for the ImGui backend to refuse.
bool backend_failure_injected() noexcept { return g_failBackendStep; }
#else
constexpr bool backend_failure_injected() noexcept { return false; }
#endif

void draw_editor_panels(float frameMs, float utilizationPct) noexcept {
  static_cast<void>(frameMs);
  static_cast<void>(utilizationPct);
  project_hub_poll_dialogs();
  // With no project open the editor is the project hub, as Unity Hub and
  // Godot's project manager are: nothing else has content to show.
  if (!has_open_project()) {
    draw_project_hub();
    return;
  }
  advance_thumbnail_frame();

  draw_top_bar();
  draw_status_bar();
  // File > Open Project's refusals; the hub that shows them inline is not
  // drawn while a project is open.
  draw_project_open_error_popup();

  const bool showStats = core::cvar_get_bool(kShowStatsCvar, false);
  const core::EngineStats stats = core::get_engine_stats();
  // Kept whether or not the Profiler is open, so opening it shows the
  // frames that just ran.
  frame_history_push(stats);

  const ImGuiID dockspace = draw_dock_space();
  draw_scene_viewport_panel();
  draw_game_view_panel();
  draw_entities_panel();
  draw_inspector_panel();
  // One lightweight overlay and one Profiler window, both off until asked
  // for, as Unity's Game view Stats and Profiler window are.
  // Nothing is drawn over the Game view in the frame a screenshot takes.
  if (showStats && !game_view_screenshot_capturing()) {
    draw_in_game_stats_overlay(stats);
  }
  draw_profiler_panel(stats);
  draw_asset_browser_panel();
  draw_console_panel();
  draw_material_editor_panel();
  draw_particle_editor_panel();
  draw_post_profile_editor_panel();
  draw_rendering_panel();
  draw_editor_preferences_panel();
  draw_project_settings_panel();
  apply_panel_focus();
  frame_docked_panels(dockspace);
  mark_front_tabs(dockspace);
}

/// Registers the editor's console commands. A repeated initialization
/// finds each already registered.
void register_editor_console_commands() noexcept {
  static_cast<void>(register_screenshot_command());
  static_cast<void>(register_recording_commands());
  static_cast<void>(register_audio_preview_command());
  static_cast<void>(register_import_contents_command());
  static_cast<void>(register_asset_create_command());
  static_cast<void>(register_reimport_commands(&editor_session().reimport));
  static_cast<void>(register_asset_refresh_commands());
  static_cast<void>(register_asset_move_command(&editor_session().reimport));
  static_cast<void>(register_selection_commands());
  static_cast<void>(register_action_commands());
  static_cast<void>(register_scene_view_command());
}

} // namespace

#if defined(ENGINE_TEST_HOOKS)
void inject_editor_initialize_failure(bool fail) noexcept {
  g_failBackendStep = fail;
}
#endif

/// Initializes the owning system for editor.
bool initialize_editor(void *sdlWindow) noexcept {
  if (editor_session().initialized) {
    return true;
  }

  if (sdlWindow == nullptr) {
    return false;
  }

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  // A click on a number opens it for typing; a drag still scrubs it.
  io.ConfigDragClickToInputText = true;
#if defined(NDEBUG)
  // Two items under one id draw a red box that speaks to whoever wrote
  // them; an author using the editor cannot act on it.
  io.ConfigDebugHighlightIdConflicts = false;
#endif

  // Before the layout is read: its preference lines set these.
  register_stats_cvars();
  register_panel_cvars();
  register_editor_preferences();
  register_editor_theme();
  register_window_frame();
  register_project_settings();
  // Before any frame: takes layout persistence off ImGui's truncating
  // ini writer and restores the stored layout, with the docking flag above
  // set when the dock settings are parsed.
  static_cast<void>(editor_layout_initialize());
  open_editor_window();

  static_cast<void>(core::cvar_register_bool(
      "editor.autoplay", false,
      "Enter play mode on the first eligible frame (scripted verification "
      "runs)"));
  build_editor_look();
  register_thumbnail_cache_cvars();
  console_capture_initialize();
  register_editor_console_commands();

  // The bgfx ImGui backend owns its device objects; the platform
  // window handle is all SDL needs. A backend failure must release every
  // resource acquired above — the console-capture sink included, whose
  // registered flag would otherwise survive the core logging restart that
  // follows a failed editor bootstrap and skip re-registration, silently
  // losing Console diagnostics for the whole retry session.
  if (backend_failure_injected() ||
      !ImGui_ImplSDL3_InitForOther(static_cast<SDL_Window *>(sdlWindow))) {
    ImGui::DestroyContext();
    console_capture_shutdown();
    return false;
  }
  if (!ImGui_ImplBgfx_Init()) {
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    console_capture_shutdown();
    return false;
  }

  editor_session().initialized = true;
  scene_document_arm_startup_scene();
  project_hub_note_open_project();
  if (!has_open_project()) {
    project_hub_seed_bundled_sample();
  }
  return true;
}

/// Shuts down the owning system for editor.
void shutdown_editor() noexcept {
  if (!editor_session().initialized) {
    return;
  }

  // A camera drag in progress lets the mouse go before the editor does.
  cancel_view_drag(editor_session().sceneDrag);
  stop_audio_preview();
  // A cook ended part way would leave its outputs and stamp out of step.
  editor_session().reimport.finish(kReimportShutdownWaitNs);
  editor_session().imports.reset();
  editor_session().assetRefresh = AssetRefreshState{};
  // Clean unless the run is ending on a fatal: the quit prompt has
  // already settled unsaved changes.
  autosave_end_session();

  // Persisted while the context still exists; a failed write leaves the
  // previously stored layout intact rather than emptying it.
  static_cast<void>(editor_layout_save());

  ImGui_ImplBgfx_Shutdown();
  ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();

  console_capture_shutdown();
  clear_thumbnail_cache();
  reset_material_editor();
  reset_particle_editor(editor_session().particleEditor);
  reset_value_document(editor_session().postProfileEditor);
  editor_session().commandHistory.clear();
  // A native dialog this session left open may still deliver later; its
  // result must not open or save a path in whatever session comes next.
  scene_document_retire_dialogs();

  editor_session().initialized = false;
  editor_session().world = nullptr;
  editor_session().autoplayConsumed = false;
  clear_entity_selection();
  editor_session().playState = PlayState::Stopped;
  editor_session().playSnapshotBuffer.reset();
  editor_session().playSnapshotSize = 0U;
  editor_session().hasPlaySnapshot = false;
  editor_session().worldRestoreFailed = false;
  editor_session().playStopPending = false;
  reset_editor_session_residue();
}

void reset_editor_session_residue() noexcept {
  asset_index_reset();
  // A transition recorded but never drained must not reach the next
  // session's runtime as that session's first edge.
  editor_session().playTransitions = {};
  editor_session().playTransitionHead = 0U;
  editor_session().playTransitionCount = 0U;
  editor_layout_reset();
  // The browser state and Recent Scenes are the open project's; the next
  // project reads its own.
  content_browser_state_reset();
  reset_script_property_schemas();
  recent_scenes_forget();
  editor_session().pickers = ReferencePickerState{};
  editor_session().console = ConsolePanelState{};
  editor_session().inspector = InspectorPanelState{};
  editor_session().sceneDrag = ViewDragState{};
  editor_session().sceneMouseDeltaX = 0.0F;
  editor_session().sceneMouseDeltaY = 0.0F;
  editor_session().sceneFocusLost = false;
  editor_session().pendingViewFocus = nullptr;
  editor_session().layoutResetRequested = false;
  editor_session().layoutScale = LayoutScaleState{};
  editor_session().lastFocusedPanel = EditorPanel::Scene;
  editor_session().actionAfterTyping = EditorAction::Count;
  editor_session().typingEnded = false;
  project_hub_reset();
}

namespace {

/// Begins an ImGui frame on both backends: the editor's, and the loading
/// screen's, which draws before the editor's first frame.
void begin_imgui_frame() noexcept {
  ImGui_ImplBgfx_NewFrame();
  ImGui_ImplSDL3_NewFrame();
  keep_size_while_minimized();
  ImGui::NewFrame();
}

void present_loading_screen(runtime::LoadingStage stage) noexcept {
  if (stage == runtime::LoadingStage::Assets) {
    note_assets_before_opening();
  }
  if (loading_screen_shown()) {
    // The back buffer follows the window here, as a frame's begin makes it
    // follow, so the splash is drawn at the splash's own size.
    renderer::device_begin_frame(renderer::render_device());
    begin_imgui_frame();
    present_loading_frame(stage);
  }
}

} // namespace

void editor_new_frame(float interpolationAlpha) noexcept {
  if (!editor_session().initialized) {
    return;
  }
  // First, while the World is still the one this frame's views show.
  editor_session().sceneViewAlpha = interpolationAlpha;
  queue_scene_marks(interpolationAlpha);
  end_splash_when_loaded();

  // Applies any native file-dialog result queued since the last frame and
  // refreshes the title bar before drawing, so both reflect this frame's
  // document state rather than lagging one frame behind.
  scene_document_poll_dialog_result();
  // Before the startup scene, which waits while the previous session's
  // copy is offered for recovery.
  if (has_open_project() && (editor_session().world != nullptr)) {
    static_cast<void>(autosave_begin_session());
  }
  scene_document_open_startup_scene();
  static_cast<void>(autosave_tick(core::platform_ticks_ns()));
  update_project_assets(core::platform_ticks_ns());
  scene_document_update_window_title();

  // Between frames, so a theme, accent or interface scale chosen last frame
  // (Preferences, the console, an agent) draws this one whole.
  static_cast<void>(refresh_editor_theme());
  refresh_editor_scale();
  update_menu_keys();
  begin_imgui_frame();
  ImGuizmo::BeginFrame();

  // While the game has the keyboard (the Game view focused in play), its
  // keys are the game's, not editor shortcuts: W is a move, not a gizmo.
  // The hub has no scene for them to act on.
  if (has_open_project()) {
    dispatch_editor_shortcuts();
  }
}

void editor_render(float frameMs, float utilizationPct) noexcept {
  if (!editor_session().initialized) {
    return;
  }

  draw_editor_panels(frameMs, utilizationPct);
  draw_loading_overlay();
  // A preview plays only for the selection, and only while editing.
  update_audio_preview(selected_entity(), world_is_editable(),
                       editor_session().selectedAssetPath);
  // The frame's relative motion is spent, whether or not a drag read it.
  editor_session().sceneMouseDeltaX = 0.0F;
  editor_session().sceneMouseDeltaY = 0.0F;
  draw_window_shadows();
  ImGui::Render();
  ImGui_ImplBgfx_RenderDrawData(ImGui::GetDrawData());

  // Services the flag ImGui raises in place of its own periodic write,
  // so an interrupted session loses at most the changes since the last
  // settle rather than the whole layout.
  editor_layout_save_if_dirty();
}

void editor_process_event(const core::PlatformEvent &event) noexcept {
  if (!editor_session().initialized) {
    return;
  }
  // The Scene view's camera drags read the platform's relative motion,
  // which keeps coming while a captured cursor stands still, and end when
  // the window loses focus (editor_view_drag.h).
  if (event.kind == core::PlatformEventKind::MouseMove) {
    editor_session().sceneMouseDeltaX += event.deltaX;
    editor_session().sceneMouseDeltaY += event.deltaY;
  } else if (event.kind == core::PlatformEventKind::WindowFocusLost) {
    editor_session().sceneFocusLost = true;
  } else if (event.kind == core::PlatformEventKind::WindowFocusGained) {
    look_for_asset_changes();
  }

  // Otherwise only the native event is read here: the ImGui SDL3 backend
  // is written against SDL and consumes events the engine does not model
  // (pointer enter and leave, text, IME), which is why every event
  // reaches it.
  if (event.native == nullptr) {
    return;
  }

  ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event *>(event.native));
}

void editor_set_world(runtime::World *world) noexcept {
  // Every world change is a full session transition: history, selection,
  // play state, and the Play snapshot all belong to the previous world, so
  // none of them may survive a rebind (a retained snapshot would let Stop
  // restore world A's contents into world B).
  if (editor_session().world != world) {
    stop_audio_preview();
    inspector_abandon_pending_edit();
    reset_material_editor();
    editor_session().commandHistory.clear();
    gizmo_abandon_gesture();
    clear_entity_selection();
    editor_session().playState = PlayState::Stopped;
    editor_session().stepRequested = false;
    editor_session().playSnapshotSize = 0U;
    editor_session().hasPlaySnapshot = false;
    editor_session().playSnapshotWorld = nullptr;
    editor_session().worldRestoreFailed = false;
    // The old world's restore is moot, and the snapshot it needed is gone.
    editor_session().playStopPending = false;
    ++editor_session().documentGeneration;
    scene_document_reset_for_world_switch();
    cancel_entity_rename();
    use_authoring_ids(world);
  }
  editor_session().world = world;
}

bool editor_is_playing() noexcept { return editor_session().playState == PlayState::Playing; }

bool editor_is_paused() noexcept { return editor_session().playState == PlayState::Paused; }

/// Hands one pending Step click to the runtime; only fires while paused.
bool editor_consume_step_request() noexcept {
  EditorSession &session = editor_session();
  if ((session.playState != PlayState::Paused) || !session.stepRequested) {
    return false;
  }
  session.stepRequested = false;
  return true;
}

bool editor_may_quit() noexcept {
  if (!editor_session().initialized) {
    return true; // no editor session bound: nothing to protect
  }
  // Quitting during play routes through the Stop flow first, so on_end_play
  // dispatch and the authored-world restore behave exactly like the Stop
  // button. The pipeline drains that Stop before the next UI pass, the first
  // that can answer the unsaved-change prompt armed below, so a Save chosen
  // there always writes the restored authored world.
  if (editor_session().playState != PlayState::Stopped) {
    stop_play_mode();
  }
  return request_scene_quit();
}

/// Runtime quit-request bridge hook: true lets the runtime
/// quit immediately (document was clean); false means the unsaved-change
/// prompt was armed instead, and the runtime must not quit until it
/// resolves PendingSceneAction::Quit (Discard, or a successful Save), or
/// that Exit runs once a field has handed over what is typed in it.
bool editor_handle_quit_request() noexcept {
  // What is being typed belongs to the document the guard asks about. The
  // hub has no document, and dispatches no action that waits.
  if (editor_session().initialized && has_open_project() &&
      run_after_typing(EditorAction::Exit)) {
    return false;
  }
  return editor_may_quit();
}

namespace {

// In play the game's input follows the Game view, as in other editors:
// the keyboard while the Game view has focus, the mouse while it also
// hovers it. Everywhere else the editor keeps the input it would have.
bool editor_wants_capture_keyboard() noexcept {
  if (!editor_session().initialized) {
    return false;
  }
  if (editor_session().playState != PlayState::Stopped) {
    return !game_owns_keyboard();
  }
  return ImGui::GetIO().WantCaptureKeyboard;
}

bool editor_wants_capture_mouse() noexcept {
  if (!editor_session().initialized) {
    return false;
  }
  if (editor_session().playState != PlayState::Stopped) {
    return !(game_owns_keyboard() && editor_session().gameViewHovered);
  }
  return ImGui::GetIO().WantCaptureMouse;
}

namespace {

/// The bridge's initialize: the ImGui SDL3 backend needs the SDL window
/// itself, and this TU is the one sanctioned SDL consumer above the
/// platform layer, so it asks SDL for the engine's only window rather
/// than core handing an SDL object out through its public API.
bool initialize_editor_on_platform_window() noexcept {
  int count = 0;
  SDL_Window **windows = SDL_GetWindows(&count);
  SDL_Window *window =
      ((windows != nullptr) && (count > 0)) ? windows[0] : nullptr;
  SDL_free(windows);
  return initialize_editor(window);
}

} // namespace

const runtime::EditorBridge kRuntimeEditorBridge = {
    &initialize_editor_on_platform_window,
    &shutdown_editor,
    &editor_new_frame,
    &editor_render,
    &editor_process_event,
    &editor_set_world,
    &editor_is_playing,
    &editor_is_paused,
    &editor_wants_capture_keyboard,
    &editor_wants_capture_mouse,
    &editor_consume_step_request,
    &editor_handle_quit_request,
    &consume_play_transition,
    &finish_play_stop,
    &editor_scene_view,
    &editor_game_view_visible,
    &write_recovery_copy,
    &game_owns_keyboard,
    &begin_agent_edit,
    &end_agent_edit,
    &open_agent_scene,
    &save_agent_scene,
    &present_loading_screen,
};

[[maybe_unused]] const bool kEditorBridgeRegistered = []() noexcept {
  runtime::set_editor_bridge(&kRuntimeEditorBridge);
  return true;
}();

} // namespace

} // namespace engine::editor

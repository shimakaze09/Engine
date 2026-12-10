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
#include "imgui_internal.h"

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
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include "ImGuizmo.h"

#include "engine/editor/command_history.h"

#include <stb_image.h>

#include "editor_agent_edits.h"
#include "editor_audio_preview.h"
#include "editor_autosave.h"
#include "editor_commands.h"
#include "editor_console_capture.h"
#include "editor_entity_rename.h"
#include "editor_fonts.h"
#include "editor_frame_history.h"
#include "editor_import_contents.h"
#include "editor_layout.h"
#include "editor_material_edit.h"
#include "editor_panels_assets.h"
#include "editor_panels_console.h"
#include "editor_panels_diagnostics.h"
#include "editor_panels_inspector.h"
#include "editor_panels_main.h"
#include "editor_panels_material.h"
#include "editor_panels_rendering.h"
#include "editor_panels_viewport.h"
#include "editor_play_mode.h"
#include "editor_play_recording.h"
#include "editor_preferences.h"
#include "editor_project_hub.h"
#include "editor_project_settings.h"
#include "editor_recovery.h"
#include "editor_scene_document.h"
#include "editor_screenshot.h"
#include "editor_script_properties.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_startup_scene.h"

namespace engine::editor {

namespace {

/// Test-only switch: makes the next initialize_editor fail at the ImGui
/// backend step, after every earlier resource (console capture included)
/// is acquired — the failure shape a windowed run reaches when a backend
/// refuses, which headless tests cannot provoke for real.
bool g_forceInitializeFailureForTests = false;

void setup_default_dock_layout(ImGuiID dockspaceId) noexcept {
  ImGui::DockBuilderRemoveNode(dockspaceId);
  ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->Size);

  ImGuiID center = dockspaceId;
  ImGuiID left = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.20F,
                                             nullptr, &center);
  ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.25F,
                                              nullptr, &center);
  ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.25F,
                                               nullptr, &center);

  ImGui::DockBuilderDockWindow("Entities", left);
  ImGui::DockBuilderDockWindow("Inspector", right);
  ImGui::DockBuilderDockWindow("Assets", bottom);
  ImGui::DockBuilderDockWindow("Log", bottom);
  ImGui::DockBuilderDockWindow(kGameViewWindow, center);
  ImGui::DockBuilderDockWindow(kSceneViewWindow, center);

  ImGui::DockBuilderFinish(dockspaceId);
}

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

  draw_main_menu_bar();
  // File > Open Project's refusals; the hub that shows them inline is not
  // drawn while a project is open.
  draw_project_open_error_popup();
  draw_toolbar();

  const bool showStats = core::cvar_get_bool(kShowStatsCvar, false);
  const core::EngineStats stats = core::get_engine_stats();
  // Kept whether or not the Profiler is open, so opening it shows the
  // frames that just ran.
  frame_history_push(stats);

  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  if (viewport == nullptr) {
    return;
  }

  const float menuBarHeight = ImGui::GetFrameHeight();
  const float toolbarHeight = ImGui::GetFrameHeightWithSpacing();
  const float topOffset = menuBarHeight + toolbarHeight;

  ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x, viewport->Pos.y + topOffset));
  ImGui::SetNextWindowSize(
      ImVec2(viewport->Size.x, viewport->Size.y - topOffset));
  ImGui::SetNextWindowViewport(viewport->ID);

  constexpr ImGuiWindowFlags kDockWindowFlags =
      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
      ImGuiWindowFlags_NoBackground;

  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0F);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
  ImGui::Begin("##DockSpaceHost", nullptr, kDockWindowFlags);
  ImGui::PopStyleVar(3);

  const ImGuiID dockspaceId = ImGui::GetID("EditorDockSpace");

  if (ImGui::DockBuilderGetNode(dockspaceId) == nullptr) {
    setup_default_dock_layout(dockspaceId);
  }

  ImGui::DockSpace(dockspaceId, ImVec2(0.0F, 0.0F), ImGuiDockNodeFlags_None);
  ImGui::End();

  draw_scene_viewport_panel();
  draw_game_view_panel();
  // Play and Stop bring their view to the front once both panels exist.
  if (editor_session().pendingViewFocus != nullptr) {
    ImGui::SetWindowFocus(editor_session().pendingViewFocus);
    editor_session().pendingViewFocus = nullptr;
  }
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
  draw_rendering_panel();
  draw_editor_preferences_panel();
  draw_project_settings_panel();
}

/// Applies the editor's visual theme: neutral dark palette, one restrained
/// accent hue, soft rounding, and roomier spacing than ImGui's defaults.
void apply_editor_style() noexcept {
  ImGui::StyleColorsDark();
  ImGuiStyle &style = ImGui::GetStyle();

  style.WindowRounding = 4.0F;
  style.ChildRounding = 4.0F;
  style.FrameRounding = 3.0F;
  style.PopupRounding = 3.0F;
  style.GrabRounding = 3.0F;
  style.TabRounding = 3.0F;
  style.ScrollbarRounding = 6.0F;
  style.WindowPadding = ImVec2(10.0F, 8.0F);
  style.FramePadding = ImVec2(8.0F, 4.0F);
  style.ItemSpacing = ImVec2(8.0F, 5.0F);
  style.ItemInnerSpacing = ImVec2(6.0F, 4.0F);
  style.IndentSpacing = 18.0F;
  style.ScrollbarSize = 12.0F;
  style.GrabMinSize = 10.0F;
  style.WindowBorderSize = 1.0F;
  style.FrameBorderSize = 0.0F;
  style.TabBarBorderSize = 1.0F;
  style.WindowMenuButtonPosition = ImGuiDir_None;

  ImVec4 *colors = style.Colors;
  const ImVec4 bg(0.106F, 0.113F, 0.125F, 1.0F);
  const ImVec4 bgDark(0.082F, 0.086F, 0.094F, 1.0F);
  const ImVec4 bgLight(0.145F, 0.153F, 0.169F, 1.0F);
  const ImVec4 frame(0.175F, 0.184F, 0.204F, 1.0F);
  const ImVec4 accent(0.257F, 0.469F, 0.700F, 1.0F);
  const ImVec4 accentHover(0.312F, 0.539F, 0.781F, 1.0F);
  const ImVec4 accentActive(0.211F, 0.406F, 0.622F, 1.0F);

  colors[ImGuiCol_WindowBg] = bg;
  colors[ImGuiCol_ChildBg] = bg;
  colors[ImGuiCol_PopupBg] = bgDark;
  colors[ImGuiCol_MenuBarBg] = bgDark;
  colors[ImGuiCol_TitleBg] = bgDark;
  colors[ImGuiCol_TitleBgActive] = bgLight;
  colors[ImGuiCol_TitleBgCollapsed] = bgDark;
  colors[ImGuiCol_FrameBg] = frame;
  colors[ImGuiCol_FrameBgHovered] = ImVec4(0.22F, 0.23F, 0.26F, 1.0F);
  colors[ImGuiCol_FrameBgActive] = ImVec4(0.26F, 0.28F, 0.31F, 1.0F);
  colors[ImGuiCol_Header] = ImVec4(accent.x, accent.y, accent.z, 0.35F);
  colors[ImGuiCol_HeaderHovered] = ImVec4(accent.x, accent.y, accent.z, 0.55F);
  colors[ImGuiCol_HeaderActive] = ImVec4(accent.x, accent.y, accent.z, 0.75F);
  colors[ImGuiCol_Button] = frame;
  colors[ImGuiCol_ButtonHovered] = accentHover;
  colors[ImGuiCol_ButtonActive] = accentActive;
  colors[ImGuiCol_CheckMark] = accentHover;
  colors[ImGuiCol_SliderGrab] = accent;
  colors[ImGuiCol_SliderGrabActive] = accentHover;
  colors[ImGuiCol_Tab] = bgDark;
  colors[ImGuiCol_TabHovered] = accentHover;
  colors[ImGuiCol_TabSelected] = accent;
  colors[ImGuiCol_TabDimmed] = bgDark;
  colors[ImGuiCol_TabDimmedSelected] = bgLight;
  colors[ImGuiCol_DockingPreview] = ImVec4(accent.x, accent.y, accent.z, 0.6F);
  colors[ImGuiCol_SeparatorHovered] = accentHover;
  colors[ImGuiCol_SeparatorActive] = accent;
  colors[ImGuiCol_ResizeGrip] = ImVec4(accent.x, accent.y, accent.z, 0.25F);
  colors[ImGuiCol_ResizeGripHovered] =
      ImVec4(accent.x, accent.y, accent.z, 0.6F);
  colors[ImGuiCol_ResizeGripActive] = accent;
  colors[ImGuiCol_ScrollbarBg] = bgDark;
  colors[ImGuiCol_ScrollbarGrab] = frame;
  colors[ImGuiCol_ScrollbarGrabHovered] = bgLight;
  colors[ImGuiCol_ScrollbarGrabActive] = accent;
}

/// Registers the editor's console commands. A repeated initialization
/// finds each already registered.
void register_editor_console_commands() noexcept {
  static_cast<void>(register_screenshot_command());
  static_cast<void>(register_recording_commands());
  static_cast<void>(register_audio_preview_command());
  static_cast<void>(register_import_contents_command());
}

} // namespace

void editor_set_initialize_failure_for_tests(bool fail) noexcept {
  g_forceInitializeFailureForTests = fail;
}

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

  // Before any frame: takes layout persistence off ImGui's truncating
  // ini writer and restores the stored layout, so the docking flag above
  // is already set when the dock settings are parsed.
  // Before the layout is read: its preference lines set these.
  register_stats_cvars();
  register_editor_preferences();
  register_project_settings();
  static_cast<void>(editor_layout_initialize());
  apply_stored_window_geometry();

  static_cast<void>(core::cvar_register_float(
      "editor.ui_scale", 1.0F, "Editor UI scale multiplier"));
  static_cast<void>(core::cvar_register_bool(
      "editor.autoplay", false,
      "Enter play mode on the first eligible frame (scripted verification "
      "runs)"));
  // Content scale, not display scale: the ImGui SDL3 backend already
  // renders at the window's pixel density, so on Retina the display
  // scale's 2x would size the UI twice.
  const float uiScale = core::platform_content_scale() *
                        core::cvar_get_float("editor.ui_scale", 1.0F);
  editor_session().uiScale = uiScale;

  // Proper UI font (the 13px bitmap default reads as a debug tool), with a
  // CJK face merged behind it; see editor_fonts.h. The preference that
  // names it was restored with the layout above.
  const EditorFontResult fonts = load_editor_fonts(
      io.Fonts, 17.0F * uiScale, core::cvar_get_string("editor.cjk_font", ""));
  set_loaded_cjk_font(fonts.cjkPath);

  apply_editor_style();
  ImGui::GetStyle().ScaleAllSizes(uiScale);
  // ImGuizmo's line widths and handle sizes are pixels too; its overall
  // extent is a fraction of the view (SetGizmoSizeClipSpace), so it
  // already follows the viewport and is left as is.
  const ImGuizmo::Style gizmoDefaults{};
  ImGuizmo::Style &gizmoStyle = ImGuizmo::GetStyle();
  gizmoStyle.TranslationLineThickness =
      gizmoDefaults.TranslationLineThickness * uiScale;
  gizmoStyle.TranslationLineArrowSize =
      gizmoDefaults.TranslationLineArrowSize * uiScale;
  gizmoStyle.RotationLineThickness =
      gizmoDefaults.RotationLineThickness * uiScale;
  gizmoStyle.RotationOuterLineThickness =
      gizmoDefaults.RotationOuterLineThickness * uiScale;
  gizmoStyle.ScaleLineThickness = gizmoDefaults.ScaleLineThickness * uiScale;
  gizmoStyle.ScaleLineCircleSize = gizmoDefaults.ScaleLineCircleSize * uiScale;
  gizmoStyle.HatchedAxisLineThickness =
      gizmoDefaults.HatchedAxisLineThickness * uiScale;
  gizmoStyle.CenterCircleSize = gizmoDefaults.CenterCircleSize * uiScale;

  static_cast<void>(core::cvar_register_bool(
      "editor.show_log", true, "Toggle the editor Log panel (Window menu)"));
  register_rendering_panel_cvars();
  register_thumbnail_cache_cvars();
  console_capture_initialize();
  register_editor_console_commands();

  // The bgfx ImGui backend owns its device objects; the platform
  // window handle is all SDL needs. A backend failure must release every
  // resource acquired above — the console-capture sink included, whose
  // registered flag would otherwise survive the core logging restart that
  // follows a failed editor bootstrap and skip re-registration, silently
  // losing Console diagnostics for the whole retry session. The test seam
  // stands in for a backend failure on runs with no window system.
  if (g_forceInitializeFailureForTests ||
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
  project_hub_reset();
}

void editor_new_frame() noexcept {
  if (!editor_session().initialized) {
    return;
  }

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
  scene_document_update_window_title();

  ImGui_ImplBgfx_NewFrame();
  ImGui_ImplSDL3_NewFrame();
  ImGui::NewFrame();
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
  // A preview plays only for the selection, and only while editing.
  update_audio_preview(selected_entity(), world_is_editable());
  // The frame's relative motion is spent, whether or not a drag read it.
  editor_session().sceneMouseDeltaX = 0.0F;
  editor_session().sceneMouseDeltaY = 0.0F;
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

/// Runtime quit-request bridge hook: true lets the runtime
/// quit immediately (document was clean); false means the unsaved-change
/// prompt was armed instead, and the runtime must not quit until it
/// resolves PendingSceneAction::Quit (Discard, or a successful Save).
bool editor_handle_quit_request() noexcept {
  if (!editor_session().initialized) {
    return true; // no editor session bound: nothing to protect
  }
  // Window-close during play routes through the Stop flow first, so
  // on_end_play dispatch and the authored-world restore behave exactly
  // like the Stop button. The pipeline drains that Stop this same frame,
  // before any UI pass, so a Save chosen from the unsaved-change prompt
  // armed below always writes the restored authored world.
  if (editor_session().playState != PlayState::Stopped) {
    stop_play_mode();
  }
  return request_scene_quit();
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
};

[[maybe_unused]] const bool kEditorBridgeRegistered = []() noexcept {
  runtime::set_editor_bridge(&kRuntimeEditorBridge);
  return true;
}();

} // namespace

} // namespace engine::editor

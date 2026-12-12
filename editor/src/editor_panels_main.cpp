// Implements the editor main menu bar, play toolbar, and entity hierarchy
// panel. Split out of editor.cpp (REVIEW_FINDINGS A3).

#include "editor_panels_main.h"

#include "editor_asset_documents.h"
#include "editor_asset_place.h"
#include "editor_autosave.h"
#include "editor_commands.h"
#include "editor_entity_menus.h"
#include "editor_entity_rename.h"
#include "editor_hierarchy_walk.h"
#include "editor_panels_console.h"
#include "editor_panels_diagnostics.h"
#include "editor_play_mode.h"
#include "editor_play_recording.h"
#include "editor_play_recording_menu.h"
#include "editor_project_hub.h"
#include "editor_scene_document.h"
#include "editor_scene_templates.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_entity_symbol.h"
#include "editor_facet_controls.h"
#include "editor_theme.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <vector>

#include "engine/core/cvar.h"
#include "engine/core/engine_stats.h"
#include "engine/core/engine_version.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/mem_tracker.h"
#include "engine/core/platform.h"
#include "engine/core/profiler.h"
#include "engine/core/reflect.h"
#include "engine/core/string_util.h"
#include "engine/editor/editor_camera.h"
#include "engine/engine.h"
#include "engine/math/interpolation.h"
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

namespace engine::editor {

/// Appends `text` to `out` while it fits; `used` is how much is filled.
static void append_text(char *out, std::size_t size, std::size_t *used,
                        const char *text) noexcept {
  const int wrote = std::snprintf(out + *used, size - *used, "%s", text);
  if (wrote > 0) {
    *used = std::min(size - 1U, *used + static_cast<std::size_t>(wrote));
  }
}

/// The quit and project-switch prompt's question, naming every unsaved
/// document it covers: the scene when it is dirty, then each dirty asset
/// document as its kind and path.
static void quit_question(char *out, std::size_t size) noexcept {
  std::size_t used = 0U;
  append_text(out, size, &used, "Save changes to");
  const char *separator = " ";
  char name[600] = {};
  if (scene_document_is_dirty()) {
    std::snprintf(name, sizeof(name), "%s\"%s\"", separator,
                  scene_document_display_name());
    append_text(out, size, &used, name);
    separator = " and ";
  }
  AssetDocumentRef documents[kEditorAssetDocumentCount] = {};
  const std::size_t count =
      editor_asset_documents(documents, kEditorAssetDocumentCount);
  for (std::size_t i = 0U; i < count; ++i) {
    if (asset_document_is_dirty(*documents[i].document,
                                *documents[i].history)) {
      std::snprintf(name, sizeof(name), "%s%s \"%s\"", separator,
                    documents[i].kind, documents[i].document->virtualPath);
      append_text(out, size, &used, name);
      separator = " and ";
    }
  }
  append_text(out, size, &used, " before quitting?");
}

/// Draws the Save/Discard/Cancel confirm modal that gates
/// New/Open/quit while the document is dirty; the decision itself is
/// production logic in editor_scene_document.cpp/scene_document_prompt_*,
/// this function only presents it.
static void draw_unsaved_changes_prompt() noexcept {
  if (!scene_document_prompt_open()) {
    return;
  }

  constexpr const char *kPopupId = "Unsaved Changes###scene_unsaved_prompt";
  if (!ImGui::IsPopupOpen(kPopupId)) {
    ImGui::OpenPopup(kPopupId);
  }

  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  if (viewport != nullptr) {
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5F, 0.5F));
  }

  if (ImGui::BeginPopupModal(kPopupId, nullptr,
                             ImGuiWindowFlags_AlwaysAutoResize)) {
    // The prompt names every document it stands for, so Save and Discard
    // read as decisions about exactly those documents.
    if (scene_document_prompt_covers_assets()) {
      char question[1024] = {};
      quit_question(question, sizeof(question));
      ImGui::TextUnformatted(question);
    } else {
      ImGui::Text("Save changes to \"%s\" before continuing?",
                  scene_document_display_name());
    }
    const char *error = scene_document_last_error();
    if (error[0] != '\0') {
      ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s", error);
    }

    if (ImGui::Button("Save")) {
      scene_document_prompt_choose_save();
    }
    ImGui::SameLine();
    if (ImGui::Button("Discard")) {
      ImGui::CloseCurrentPopup();
      scene_document_prompt_choose_discard();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
      ImGui::CloseCurrentPopup();
      scene_document_prompt_choose_cancel();
    }

    if (!scene_document_prompt_open()) {
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

/// Draws the Recover/Inspect/Discard modal the first frame of a session
/// raises when the last session did not end cleanly and left an unsaved
/// copy (editor_autosave.h decides; this only presents it). The startup
/// scene waits for the choice.
static void draw_recovery_prompt() noexcept {
  const AutosaveRecord *record = autosave_pending_recovery();
  if (record == nullptr) {
    return;
  }
  constexpr const char *kPopupId = "Recover Unsaved Work###autosave_recovery";
  if (!ImGui::IsPopupOpen(kPopupId)) {
    ImGui::OpenPopup(kPopupId);
  }
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  if (viewport != nullptr) {
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5F, 0.5F));
  }
  if (ImGui::BeginPopupModal(kPopupId, nullptr,
                             ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextUnformatted("The last editor session did not end cleanly.");
    ImGui::Text("It kept an unsaved copy of \"%s\" from %s%s.",
                record->sceneName, record->savedAt,
                record->beforePlay ? ", as it was before Play" : "");
    if (record->scenePath[0] != '\0') {
      ImGui::TextDisabled("Scene: %s", record->scenePath);
    }
    ImGui::TextDisabled("Copy: %s", record->file);
    const char *error = autosave_recovery_error();
    if (error[0] != '\0') {
      ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s", error);
    }
    if (ImGui::Button("Recover")) {
      static_cast<void>(autosave_choose_recovery(RecoveryChoice::Recover));
    }
    ImGui::SetItemTooltip("Open the copy as the scene, unsaved. Save replaces "
                          "the scene's file; until then it is unchanged.");
    ImGui::SameLine();
    if (ImGui::Button("Inspect")) {
      static_cast<void>(autosave_choose_recovery(RecoveryChoice::Inspect));
    }
    ImGui::SetItemTooltip("Open the copy as an untitled scene, to look at or "
                          "Save As elsewhere. The scene's file is unchanged.");
    ImGui::SameLine();
    if (ImGui::Button("Discard")) {
      static_cast<void>(autosave_choose_recovery(RecoveryChoice::Discard));
    }
    ImGui::SetItemTooltip("Open the project as usual. The copy stays on disk "
                          "until a later autosave replaces it.");
    if (!autosave_recovery_pending()) {
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

/// Draws the Overwrite/Reload/Save As/Cancel modal a Save raises when the
/// scene's file changed on disk since it was opened or last saved, as
/// Unity asks about a scene modified outside the editor. The decisions are
/// scene_document_conflict_*; this only presents them.
static void draw_disk_conflict_prompt() noexcept {
  if (!scene_document_conflict_open()) {
    return;
  }
  constexpr const char *kPopupId = "File Changed on Disk###scene_disk_conflict";
  if (!ImGui::IsPopupOpen(kPopupId)) {
    ImGui::OpenPopup(kPopupId);
  }
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  if (viewport != nullptr) {
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5F, 0.5F));
  }
  if (ImGui::BeginPopupModal(kPopupId, nullptr,
                             ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextUnformatted(scene_document_last_error());
    ImGui::TextUnformatted(
        "Overwrite replaces the file with your edits. Reload discards your "
        "edits and opens the file as it is now. Save As keeps both.");
    if (ImGui::Button("Overwrite")) {
      ImGui::CloseCurrentPopup();
      scene_document_conflict_choose_overwrite();
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload")) {
      ImGui::CloseCurrentPopup();
      scene_document_conflict_choose_reload();
    }
    ImGui::SameLine();
    if (ImGui::Button("Save As...")) {
      ImGui::CloseCurrentPopup();
      scene_document_conflict_choose_save_as();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
      ImGui::CloseCurrentPopup();
      scene_document_conflict_choose_cancel();
    }
    if (!scene_document_conflict_open()) {
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

/// Draws the primitives and spawns the chosen one at the editor camera's
/// focus point, as the new selection.
static void draw_primitive_menu_items_and_spawn() noexcept {
  static_cast<void>(run_entity_menu_choice(draw_primitive_menu_items(),
                                           EntitySpawnPlacement{}));
}

constexpr const char *kAboutPopupId = "About Engine";

/// Help > About: the engine version and the one-line build identity a bug
/// report should carry, with a button that copies it.
static void draw_about_popup() noexcept {
  if (!ImGui::BeginPopupModal(kAboutPopupId, nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }
  ImGui::Text("Engine %s", core::engine_version_string());
  ImGui::Separator();
  ImGui::TextUnformatted("Revision: " ENGINE_BUILD_DESCRIBE);
  ImGui::TextUnformatted("Compiler: " ENGINE_BUILD_COMPILER);
  ImGui::TextUnformatted("Configuration: " ENGINE_BUILD_TYPE);
  ImGui::TextUnformatted("Platform: " ENGINE_BUILD_PLATFORM);
  ImGui::TextUnformatted("Floating point: " ENGINE_BUILD_FLOAT);
  ImGui::Separator();
  if (ImGui::Button("Copy build info")) {
    ImGui::SetClipboardText(core::engine_build_id());
  }
  ImGui::SameLine();
  if (ImGui::Button("Close")) {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

/// File > New Scene from Template: the built-in template, then the
/// project's own. Read only while the menu is open, so a template added on
/// disk shows the next time it opens.
static void draw_template_menu() noexcept {
  if (!ImGui::BeginMenu("New Scene from Template", world_can_load_scene())) {
    return;
  }
  static SceneTemplate templates[kMaxSceneTemplates];
  const std::size_t count = list_scene_templates(templates, kMaxSceneTemplates);
  bool projectHeading = false;
  for (std::size_t i = 0U; i < count; ++i) {
    if (!templates[i].builtIn && !projectHeading) {
      ImGui::SeparatorText("This project's templates");
      projectHeading = true;
    }
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::MenuItem(templates[i].label)) {
      request_scene_new_from_template(templates[i].path);
    }
    ImGui::SetItemTooltip("%s",
                          templates[i].builtIn
                              ? "A camera and a light, as a new project starts"
                              : templates[i].path);
    ImGui::PopID();
  }
  if (!projectHeading) {
    ImGui::Separator();
    ImGui::TextDisabled("Save a scene in %s/ under the project's "
                        "content to list it here",
                        kProjectSceneTemplatesFolder);
  }
  ImGui::EndMenu();
}

/// File > Recent Scenes: the open project's. An entry is the scene's path
/// in the project ("scenes/main.scene"), so two scenes of one name stay
/// apart; the ID is the row's, so equal labels could never share one.
static void draw_recent_scenes_menu() noexcept {
  const std::size_t recentCount = recent_scene_count();
  if (!ImGui::BeginMenu("Recent Scenes",
                        world_can_load_scene() && (recentCount > 0U))) {
    return;
  }
  for (std::size_t i = 0U; i < recentCount; ++i) {
    const char *entry = recent_scene_at(i);
    char path[kMaxDocumentPathLength] = {};
    const bool resolved = recent_scene_os_path(entry, path, sizeof(path));
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::MenuItem(entry, nullptr, false, resolved)) {
      request_scene_open(path);
    }
    if (resolved && ImGui::IsItemHovered()) {
      ImGui::SetTooltip("%s", path);
    }
    ImGui::PopID();
  }
  ImGui::EndMenu();
}

/// The File menu. Every item's label, chord and enabled state come from
/// the action table. Replacing or exporting the world stays available
/// after a failed Stop restore; only saving in place needs the editable
/// world.
static void draw_file_menu() noexcept {
  if (!ImGui::BeginMenu("File")) {
    return;
  }
  editor_action_menu_item(EditorAction::NewScene);
  draw_template_menu();
  editor_action_menu_item(EditorAction::OpenScene);
  draw_recent_scenes_menu();
  ImGui::Separator();
  editor_action_menu_item(EditorAction::SaveScene);
  editor_action_menu_item(EditorAction::SaveSceneAs);
  ImGui::Separator();
  // Leaving the project ends this run: the executable opens the next
  // one, or the hub, once any unsaved document is resolved.
  if (ImGui::MenuItem("Open Project...")) {
    project_hub_request_open_dialog();
  }
  if (ImGui::MenuItem("Close Project")) {
    project_hub_close_project();
  }
  ImGui::SetItemTooltip("Back to the project list");
  ImGui::Separator();
  editor_action_menu_item(EditorAction::Exit);
  ImGui::EndMenu();
}

/// A menu item that shows the window a bool cvar names, checked while it
/// shows, and toggles it.
static void window_toggle_item(const char *label, const char *cvar,
                               bool fallback, bool enabled = true) noexcept {
  const bool shown = core::cvar_get_bool(cvar, fallback);
  if (ImGui::MenuItem(label, nullptr, shown, enabled)) {
    static_cast<void>(core::cvar_set_bool(cvar, !shown));
  }
}

/// The Edit menu: history, clipboard and selection edits, play, recording
/// and the screenshot, then Project Settings and Preferences, which sit
/// under Edit as in Unity; no reference editor has a top-level Settings
/// menu.
static void draw_edit_menu() noexcept {
  if (!ImGui::BeginMenu("Edit")) {
    return;
  }
  editor_action_menu_item(EditorAction::Undo);
  editor_action_menu_item(EditorAction::Redo);
  ImGui::Separator();
  for (const EditorAction action :
       {EditorAction::Copy, EditorAction::Paste, EditorAction::PasteAsChild,
        EditorAction::Duplicate, EditorAction::Delete}) {
    editor_edit_menu_item(action);
  }
  ImGui::Separator();
  editor_edit_menu_item(EditorAction::FrameSelected);
  ImGui::Separator();
  // The play item reads Play or Stop; Pause is checked while it holds.
  editor_action_menu_item(EditorAction::PlayStop);
  editor_action_menu_item(EditorAction::Pause,
                          editor_session().playState == PlayState::Paused);
  editor_action_menu_item(EditorAction::Step);
  ImGui::Separator();
  draw_recording_menu_items();
  ImGui::Separator();
  editor_action_menu_item(EditorAction::Screenshot);
  ImGui::Separator();
  window_toggle_item("Project Settings...", "editor.show_project_settings",
                     false, has_open_project());
  window_toggle_item("Preferences...", "editor.show_preferences", false);
  ImGui::EndMenu();
}

/// Unity's GameObject menu: what the Entities panel's + Create offers.
static void draw_entity_menu() noexcept {
  if (!ImGui::BeginMenu("Entity")) {
    return;
  }
  editor_action_menu_item(EditorAction::CreateEmpty);
  if (ImGui::BeginMenu("3D Object", world_is_editable())) {
    draw_primitive_menu_items_and_spawn();
    ImGui::EndMenu();
  }
  if (draw_camera_menu_item()) {
    EntityMenuChoice choice{};
    choice.kind = EntityMenuChoice::Kind::CreateCamera;
    static_cast<void>(run_entity_menu_choice(choice, EntitySpawnPlacement{}));
  }
  ImGui::EndMenu();
}

/// The Window menu: the panels that can be hidden.
static void draw_window_menu() noexcept {
  if (!ImGui::BeginMenu("Window")) {
    return;
  }
  window_toggle_item("Log", "editor.show_log", true);
  window_toggle_item("Rendering", "editor.show_rendering", false);
  window_toggle_item("Profiler", kShowProfilerCvar, false);
  ImGui::EndMenu();
}

void draw_main_menus() noexcept {
  draw_file_menu();
  draw_edit_menu();
  draw_entity_menu();
  draw_window_menu();
  bool openAbout = false;
  if (ImGui::BeginMenu("Help")) {
    openAbout = ImGui::MenuItem("About");
    ImGui::EndMenu();
  }
  if (openAbout) {
    ImGui::OpenPopup(kAboutPopupId);
  }
  draw_about_popup();
}

void draw_document_prompts() noexcept {
  draw_unsaved_changes_prompt();
  draw_disk_conflict_prompt();
  draw_recovery_prompt();
}

/// Hard bound on hierarchy tree nesting drawn per frame; deeper nodes
/// render as leaves so corrupted or absurdly deep parent chains cannot
/// grow the render call stack without limit.
constexpr std::size_t kMaxHierarchyDrawDepth = 64U;

/// An edit a hierarchy row asked for. It is applied once the walk ends:
/// the walk follows the world's child links, which an edit made mid-walk
/// would rewrite under it.
struct PendingHierarchyEdit final {
  enum class Kind : std::uint8_t { None, Action, Menu, Reparent, PlaceAsset };
  Kind kind = Kind::None;
  EditorAction action = EditorAction::Count;
  /// What a row's right-click menu asked for, and where it creates.
  EntityMenuChoice menu{};
  EntitySpawnPlacement placement{};
  runtime::Entity target{};
  runtime::Entity newParent{};
  /// An asset dropped on a row, placed as that row's child.
  AssetPlacePayload asset{};
};

/// Draws the text field of a row being renamed over the row's label:
/// Enter or clicking away commits, Escape cancels.
static void draw_rename_field() noexcept {
  EntityRenameState &rename = entity_rename_state();
  ImGui::SameLine();
  if (rename.focusPending) {
    ImGui::SetKeyboardFocusHere();
    rename.focusPending = false;
  }
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  const bool entered = ImGui::InputText(
      "##rename", rename.buffer, sizeof(rename.buffer),
      ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  if (entered) {
    static_cast<void>(commit_entity_rename());
  } else if (ImGui::IsItemDeactivated()) {
    // The field lets go of Escape in the frame it is pressed.
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
      cancel_entity_rename();
    } else {
      static_cast<void>(commit_entity_rename());
    }
  }
}

/// The symbol an Entities row draws at its label's start.
static float entity_row_symbol_side() noexcept { return editor_px(16.0F); }

/// The row's label: spaces enough to clear its symbol, so the name, its
/// hit area and its keyboard navigation stay ImGui's own, then the name or
/// "Entity [n]", and the entity's index as the id.
static void entity_row_label(runtime::Entity entity, char *out,
                             std::size_t size) noexcept {
  const int pad =
      label_pad_spaces(entity_row_symbol_side() + editor_px(5.0F));
  runtime::NameComponent name{};
  if (editor_session().world->get_name_component(entity, &name) &&
      (name.name[0] != '\0')) {
    std::snprintf(out, size, "%*s%s###entity_%u", pad, "", name.name,
                  entity.index);
  } else {
    std::snprintf(out, size, "%*sEntity [%u]###entity_%u", pad, "",
                  entity.index, entity.index);
  }
}

/// The entity's symbol at the start of the row just drawn, in the row's
/// ink.
static void draw_entity_row_symbol(runtime::Entity entity,
                                   bool selected) noexcept {
  const float side = entity_row_symbol_side();
  const ImVec2 rowMin = ImGui::GetItemRectMin();
  const float rowHeight = ImGui::GetItemRectSize().y;
  draw_symbol(ImGui::GetWindowDrawList(),
              entity_type_symbol(
                  entity_type_facts(*editor_session().world, entity)),
              ImVec2(rowMin.x + ImGui::GetTreeNodeToLabelSpacing(),
                     rowMin.y + ((rowHeight - side) * 0.5F)),
              side, row_ink(selected, current_theme_tokens().icon));
}

/// The row's right-click menu. A right-click selects the row first, so the
/// actions and the Edit menu's act on the same entity: each acts on the
/// selection, and a child is created under this row.
static void draw_entity_row_menu(runtime::Entity entity, const char *label,
                                 PendingHierarchyEdit &pending) noexcept {
  if (!ImGui::BeginPopupContextItem(label)) {
    return;
  }
  if (!is_entity_selected(entity) && (selected_entity() != entity)) {
    select_entity(entity, false);
  }
  const EntityMenuChoice choice = draw_entity_menu_items();
  if (choice.kind != EntityMenuChoice::Kind::None) {
    pending.kind = PendingHierarchyEdit::Kind::Menu;
    pending.menu = choice;
    pending.placement.parent = entity;
  }
  ImGui::EndPopup();
}

/// The row as a drag source, and as a target for another row (reparent)
/// or a dragged asset (placed under it).
static void draw_entity_row_drag(runtime::Entity entity, const char *label,
                                 PendingHierarchyEdit &pending) noexcept {
  if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
    ImGui::SetDragDropPayload("ENTITY_INDEX", &entity.index,
                              sizeof(entity.index));
    ImGui::TextUnformatted(label);
    ImGui::EndDragDropSource();
  }
  if (!ImGui::BeginDragDropTarget()) {
    return;
  }
  if (const ImGuiPayload *payload =
          ImGui::AcceptDragDropPayload("ENTITY_INDEX")) {
    const std::uint32_t droppedIndex =
        *static_cast<const std::uint32_t *>(payload->Data);
    const runtime::Entity dropped =
        editor_session().world->find_entity_by_index(droppedIndex);
    if ((dropped != runtime::kInvalidEntity) && (dropped != entity) &&
        world_is_editable()) {
      pending.kind = PendingHierarchyEdit::Kind::Reparent;
      pending.target = dropped;
      pending.newParent = entity;
    }
  }
  if (accept_asset_place_payload(&pending.asset)) {
    pending.kind = PendingHierarchyEdit::Kind::PlaceAsset;
    pending.placement = EntitySpawnPlacement{};
    pending.placement.parent = entity;
  }
  ImGui::EndDragDropTarget();
}

/// Draws one hierarchy row with selection, its context menu and drag-drop
/// reparenting; returns whether its tree node is open.
static bool draw_entity_row(runtime::Entity entity, bool hasChildren,
                            PendingHierarchyEdit &pending) noexcept {
  char label[192] = {};
  entity_row_label(entity, label, sizeof(label));
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
                             ImGuiTreeNodeFlags_SpanAvailWidth |
                             ImGuiTreeNodeFlags_DefaultOpen;
  if (!hasChildren) {
    flags |= ImGuiTreeNodeFlags_Leaf;
  }
  const bool selected =
      is_entity_selected(entity) || (selected_entity() == entity);
  if (selected) {
    flags |= ImGuiTreeNodeFlags_Selected;
  }
  // A row being renamed keeps its node, so its children still draw, with
  // the name field in place of the label taking all of the row's input.
  if (entity_rename_active_for(entity)) {
    std::snprintf(label, sizeof(label), "###entity_%u", entity.index);
    const bool open = ImGui::TreeNodeEx(label, flags);
    draw_rename_field();
    return open;
  }
  if (selected) {
    ImGui::PushStyleColor(ImGuiCol_Text,
                          theme_color_vec4(current_accent_colors().onBase));
  }
  const bool open = ImGui::TreeNodeEx(label, flags);
  if (selected) {
    ImGui::PopStyleColor();
  }
  row_pill(selected);
  draw_entity_row_symbol(entity, selected);
  if (ImGui::IsItemClicked(ImGuiMouseButton_Left) &&
      !ImGui::IsItemToggledOpen()) {
    select_entity(entity, ImGui::GetIO().KeyCtrl);
  }
  // A double-click frames the row in the Scene view, as in Unity.
  if (ImGui::IsItemHovered() &&
      ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
      !ImGui::IsItemToggledOpen()) {
    select_entity(entity, false);
    pending.kind = PendingHierarchyEdit::Kind::Action;
    pending.action = EditorAction::FrameSelected;
  }
  draw_entity_row_menu(entity, label, pending);
  draw_entity_row_drag(entity, label, pending);
  return open;
}

/// Whether `entity`'s name, or its "Entity [n]" stand-in, holds `filter`
/// in any case.
static bool entity_matches(runtime::Entity entity,
                           const char *filter) noexcept {
  runtime::NameComponent name{};
  if (editor_session().world->get_name_component(entity, &name) &&
      (name.name[0] != '\0')) {
    return core::contains_ignoring_case(name.name, filter);
  }
  char standIn[32] = {};
  std::snprintf(standIn, sizeof(standIn), "Entity [%u]", entity.index);
  return core::contains_ignoring_case(standIn, filter);
}

/// The rows: every root entity as a tree, or, while the search holds
/// text, every matching entity as one flat list.
static void draw_entity_rows(PendingHierarchyEdit &pending) noexcept {
  const char *filter = editor_session().entities.filter;
  if (filter[0] == '\0') {
    walk_entity_hierarchy(
        *editor_session().world, kMaxHierarchyDrawDepth,
        [&pending](runtime::Entity entity, std::size_t,
                   bool hasChildren) noexcept {
          return draw_entity_row(entity, hasChildren, pending);
        },
        [](runtime::Entity) noexcept { ImGui::TreePop(); });
    return;
  }
  editor_session().world->for_each_alive(
      [&pending, filter](runtime::Entity entity) noexcept {
        if (entity_matches(entity, filter) &&
            draw_entity_row(entity, false, pending)) {
          ImGui::TreePop();
        }
      });
}

/// The scene's own row over its entities, as Unity's Hierarchy heads them
/// with the scene: its symbol, its name and, while it has unsaved changes,
/// a dot.
static void draw_scene_root_row() noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  const float glyph = entity_row_symbol_side();
  const float height = ImGui::GetFrameHeight();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImDrawList *list = ImGui::GetWindowDrawList();
  draw_symbol(list, Symbol::Scene,
              ImVec2(at.x + ImGui::GetStyle().FramePadding.x,
                     at.y + ((height - glyph) * 0.5F)),
              glyph, theme_color_u32(tokens.icon));
  const char *name = scene_document_display_name();
  push_title_font();
  const ImVec2 text = ImGui::CalcTextSize(name);
  const float textX =
      at.x + ImGui::GetStyle().FramePadding.x + glyph + editor_px(6.0F);
  list->AddText(ImVec2(textX, at.y + ((height - text.y) * 0.5F)),
                theme_color_u32(tokens.text), name);
  pop_title_font();
  ImGui::LogText("%s", name);
  if (scene_document_is_dirty()) {
    list->AddCircleFilled(ImVec2(textX + text.x + editor_px(7.0F),
                                 at.y + (height * 0.5F)),
                          editor_px(3.0F),
                          theme_color_u32(tokens.textSecondary));
    ImGui::LogText(" (edited)");
  }
  ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, height));
}

/// Draws the scene's row and the entities under it, then applies the edit
/// a row asked for.
static void draw_entity_hierarchy() noexcept {
  PendingHierarchyEdit pending{};
  draw_scene_root_row();
  begin_rows();
  draw_entity_rows(pending);
  end_rows();

  switch (pending.kind) {
  case PendingHierarchyEdit::Kind::Action:
    static_cast<void>(run_editor_action(pending.action));
    break;
  case PendingHierarchyEdit::Kind::Menu:
    static_cast<void>(run_entity_menu_choice(pending.menu, pending.placement));
    break;
  case PendingHierarchyEdit::Kind::Reparent:
    static_cast<void>(execute_reparent(pending.target, pending.newParent));
    break;
  case PendingHierarchyEdit::Kind::PlaceAsset:
    static_cast<void>(
        execute_asset_instantiate(pending.asset, pending.placement));
    break;
  case PendingHierarchyEdit::Kind::None:
  default:
    break;
  }
}

void same_line_if_button_fits(const char *nextButtonLabel) noexcept {
  const ImGuiWindow *window = ImGui::GetCurrentWindow();
  if ((window == nullptr) || (nextButtonLabel == nullptr)) {
    return;
  }
  const ImGuiStyle &style = ImGui::GetStyle();
  const float buttonWidth =
      ImGui::CalcTextSize(nextButtonLabel, nullptr, true).x +
      (style.FramePadding.x * 2.0F);
  const float nextLeft = ImGui::GetItemRectMax().x + style.ItemSpacing.x;
  if (nextLeft + buttonWidth <= window->WorkRect.Max.x) {
    ImGui::SameLine();
  }
}

/// The Entities panel's toolbar: the search over entity names, and the
/// one creation button, as Unity's Hierarchy has its "+", which opens the
/// menu right-clicking the panel's empty space opens, so a newcomer finds
/// creation without knowing to right-click.
static void draw_entities_toolbar() noexcept {
  const float side = ImGui::GetFrameHeight();
  const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
  char *filter = editor_session().entities.filter;
  static_cast<void>(search_field(
      "##entities_search", "Search", filter,
      sizeof(EntitiesPanelState::filter),
      std::max(side, ImGui::GetContentRegionAvail().x - side - gap)));
  ImGui::SameLine(0.0F, gap);
  SymbolButton create{};
  create.id = "##entities_create";
  create.symbol = Symbol::Plus;
  create.enabled = world_is_editable();
  create.tooltip = "Create an entity (also on right-click in the panel's "
                   "empty space)";
  if (symbol_button(create)) {
    ImGui::OpenPopup("entities_create_menu");
  }
  if (ImGui::BeginPopup("entities_create_menu")) {
    const EntityMenuChoice choice = draw_empty_space_menu_items();
    ImGui::EndPopup();
    static_cast<void>(run_entity_menu_choice(choice, EntitySpawnPlacement{}));
  }
}

void draw_entities_panel() noexcept {
  if (!ImGui::Begin(kEntitiesWindow)) {
    ImGui::End();
    return;
  }

  if (editor_session().world == nullptr) {
    ImGui::TextUnformatted("No world attached");
    ImGui::End();
    return;
  }

  prune_entity_selection();
  draw_entities_toolbar();
  draw_entity_hierarchy();

  // Right-clicking the panel's empty space, as in Unity's Hierarchy.
  if (ImGui::BeginPopupContextWindow("entities_space_menu",
                                     ImGuiPopupFlags_MouseButtonRight |
                                         ImGuiPopupFlags_NoOpenOverItems)) {
    const EntityMenuChoice choice = draw_empty_space_menu_items();
    ImGui::EndPopup();
    static_cast<void>(run_entity_menu_choice(choice, EntitySpawnPlacement{}));
  }

  // Dropping onto the panel background clears an entity's parent, or
  // places an asset at the root.
  ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, editor_px(24.0F)));
  if (ImGui::BeginDragDropTarget()) {
    AssetPlacePayload asset{};
    if (accept_asset_place_payload(&asset)) {
      static_cast<void>(
          execute_asset_instantiate(asset, EntitySpawnPlacement{}));
    }
    if (const ImGuiPayload *payload =
            ImGui::AcceptDragDropPayload("ENTITY_INDEX")) {
      const std::uint32_t droppedIndex =
          *static_cast<const std::uint32_t *>(payload->Data);
      const runtime::Entity dropped =
          editor_session().world->find_entity_by_index(droppedIndex);
      if ((dropped != runtime::kInvalidEntity) && world_is_editable()) {
        static_cast<void>(execute_reparent(dropped, runtime::kInvalidEntity));
      }
    }
    ImGui::EndDragDropTarget();
  }

  ImGui::End();
}

} // namespace engine::editor

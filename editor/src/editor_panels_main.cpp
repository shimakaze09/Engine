// Implements the editor main menu bar, play toolbar, and entity hierarchy
// panel. Split out of editor.cpp (REVIEW_FINDINGS A3).

#include "editor_panels_main.h"

#include "editor_asset_place.h"
#include "editor_autosave.h"
#include "editor_commands.h"
#include "editor_entity_menus.h"
#include "editor_entity_rename.h"
#include "editor_hierarchy_walk.h"
#include "editor_material_edit.h"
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
#include "editor_theme.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstring>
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
    const bool sceneDirty = scene_document_is_dirty();
    if (scene_document_prompt_covers_material()) {
      const char *materialPath = material_editor_state().virtualPath;
      if (sceneDirty) {
        ImGui::Text("Save changes to \"%s\" and material \"%s\" before "
                    "quitting?",
                    scene_document_display_name(), materialPath);
      } else {
        ImGui::Text("Save changes to material \"%s\" before quitting?",
                    materialPath);
      }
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

void draw_main_menus() noexcept {
  if (ImGui::BeginMenu("File")) {
    // Every item's label, chord and enabled state come from the action
    // table. Replacing or exporting the world stays available after a
    // failed Stop restore; only saving in place needs the editable world.
    editor_action_menu_item(EditorAction::NewScene);
    if (ImGui::BeginMenu("New Scene from Template", world_can_load_scene())) {
      // Read only while the menu is open; a template added on disk shows
      // the next time it opens.
      static SceneTemplate templates[kMaxSceneTemplates];
      const std::size_t count =
          list_scene_templates(templates, kMaxSceneTemplates);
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
        ImGui::SetItemTooltip(
            "%s", templates[i].builtIn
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
    editor_action_menu_item(EditorAction::OpenScene);

    const std::size_t recentCount = recent_scene_count();
    if (ImGui::BeginMenu("Recent Scenes",
                         world_can_load_scene() && (recentCount > 0U))) {
      for (std::size_t i = 0U; i < recentCount; ++i) {
        // The entry is the scene's path in the project ("scenes/main.scene"),
        // so two scenes of one name stay apart; the ID is the row's, so
        // equal labels could never share one.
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

  if (ImGui::BeginMenu("Edit")) {
    editor_action_menu_item(EditorAction::Undo);
    editor_action_menu_item(EditorAction::Redo);
    ImGui::Separator();
    editor_edit_menu_item(EditorAction::Copy);
    editor_edit_menu_item(EditorAction::Paste);
    editor_edit_menu_item(EditorAction::PasteAsChild);
    editor_edit_menu_item(EditorAction::Duplicate);
    editor_edit_menu_item(EditorAction::Delete);
    ImGui::Separator();
    editor_edit_menu_item(EditorAction::FrameSelected);
    ImGui::Separator();
    // The play item reads Play or Stop; Pause is checked while it holds.
    const PlayState state = editor_session().playState;
    editor_action_menu_item(EditorAction::PlayStop);
    editor_action_menu_item(EditorAction::Pause, state == PlayState::Paused);
    editor_action_menu_item(EditorAction::Step);
    ImGui::Separator();
    draw_recording_menu_items();
    ImGui::Separator();
    editor_action_menu_item(EditorAction::Screenshot);
    ImGui::Separator();
    // Project Settings and Preferences sit under Edit, as in Unity; no
    // reference editor has a top-level Settings menu.
    const bool showProjectSettings =
        core::cvar_get_bool("editor.show_project_settings", false);
    if (ImGui::MenuItem("Project Settings...", nullptr, showProjectSettings,
                        has_open_project())) {
      core::cvar_set_bool("editor.show_project_settings", !showProjectSettings);
    }
    const bool showPreferences =
        core::cvar_get_bool("editor.show_preferences", false);
    if (ImGui::MenuItem("Preferences...", nullptr, showPreferences)) {
      core::cvar_set_bool("editor.show_preferences", !showPreferences);
    }
    ImGui::EndMenu();
  }

  // Unity's GameObject menu: what the Entities panel's buttons create.
  if (ImGui::BeginMenu("Entity")) {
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

  if (ImGui::BeginMenu("Window")) {
    bool showLog = core::cvar_get_bool("editor.show_log", true);
    if (ImGui::MenuItem("Log", nullptr, showLog)) {
      core::cvar_set_bool("editor.show_log", !showLog);
    }
    const bool showRendering =
        core::cvar_get_bool("editor.show_rendering", false);
    if (ImGui::MenuItem("Rendering", nullptr, showRendering)) {
      core::cvar_set_bool("editor.show_rendering", !showRendering);
    }
    const bool showProfiler = core::cvar_get_bool(kShowProfilerCvar, false);
    if (ImGui::MenuItem("Profiler", nullptr, showProfiler)) {
      core::cvar_set_bool(kShowProfilerCvar, !showProfiler);
    }
    ImGui::EndMenu();
  }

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

/// Draws one hierarchy row with selection, its context menu and drag-drop
/// reparenting; returns whether its tree node is open.
static bool draw_entity_row(runtime::Entity entity, bool hasChildren,
                            PendingHierarchyEdit &pending) noexcept {
  // The row's symbol sits where the label starts; the label opens with
  // enough spaces to clear it, so the name, its hit area and its keyboard
  // navigation stay ImGui's own.
  const float symbolSide = editor_px(16.0F);
  const float spaceWidth = ImGui::CalcTextSize(" ").x;
  const int pad = (spaceWidth > 0.0F)
                      ? static_cast<int>(std::ceil(
                            (symbolSide + editor_px(5.0F)) / spaceWidth))
                      : 0;
  char label[192] = {};
  runtime::NameComponent name{};
  if (editor_session().world->get_name_component(entity, &name) &&
      (name.name[0] != '\0')) {
    std::snprintf(label, sizeof(label), "%*s%s###entity_%u", pad, "",
                  name.name, entity.index);
  } else {
    std::snprintf(label, sizeof(label), "%*sEntity [%u]###entity_%u", pad, "",
                  entity.index, entity.index);
  }

  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
                             ImGuiTreeNodeFlags_SpanAvailWidth |
                             ImGuiTreeNodeFlags_DefaultOpen;
  if (!hasChildren) {
    flags |= ImGuiTreeNodeFlags_Leaf;
  }
  if (is_entity_selected(entity) || (selected_entity() == entity)) {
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
  const bool selected = (flags & ImGuiTreeNodeFlags_Selected) != 0;
  const AccentColors accent = current_accent_colors();
  if (selected) {
    ImGui::PushStyleColor(ImGuiCol_Text, theme_color_vec4(accent.onBase));
  }
  const bool open = ImGui::TreeNodeEx(label, flags);
  if (selected) {
    ImGui::PopStyleColor();
  }
  {
    const ImVec2 rowMin = ImGui::GetItemRectMin();
    const ImVec2 rowMax = ImGui::GetItemRectMax();
    const float rowHeight = rowMax.y - rowMin.y;
    ImDrawList *list = ImGui::GetWindowDrawList();
    // The selection is a pill in the accent across the row, inset from the
    // panel's edges; hover is a pill in the hover tone.
    if (selected || ImGui::IsItemHovered()) {
      const ImRect work = ImGui::GetCurrentWindow()->WorkRect;
      const float inset = editor_px(2.0F);
      list->ChannelsSetCurrent(0);
      list->AddRectFilled(
          ImVec2(work.Min.x + inset, rowMin.y),
          ImVec2(work.Max.x - inset, rowMax.y),
          theme_color_u32(selected ? accent.base
                                   : current_theme_tokens().hover),
          ImGui::GetStyle().FrameRounding);
      list->ChannelsSetCurrent(1);
    }
    const Symbol symbol = entity_type_symbol(
        entity_type_facts(*editor_session().world, entity));
    draw_symbol(list, symbol,
                ImVec2(rowMin.x + ImGui::GetTreeNodeToLabelSpacing(),
                       rowMin.y + ((rowHeight - symbolSide) * 0.5F)),
                symbolSide,
                selected ? theme_color_u32(accent.onBase)
                         : theme_color_u32(current_theme_tokens().icon));
  }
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

  if (ImGui::BeginPopupContextItem(label)) {
    // A right-click selects the row first, so the actions below and the
    // Edit menu's act on the same entity: each acts on the selection, and
    // a child is created under this row.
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

  if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
    ImGui::SetDragDropPayload("ENTITY_INDEX", &entity.index,
                              sizeof(entity.index));
    ImGui::TextUnformatted(label);
    ImGui::EndDragDropSource();
  }
  if (ImGui::BeginDragDropTarget()) {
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
  return open;
}

/// Draws every root entity as a tree, then applies the edit a row asked
/// for.
static void draw_entity_hierarchy() noexcept {
  PendingHierarchyEdit pending{};
  // Rows draw on the upper channel and their selection and hover pills on
  // the lower one, so a pill sits under the row's text; ImGui's own row
  // fill is cleared, as the pill replaces it.
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->ChannelsSplit(2);
  list->ChannelsSetCurrent(1);
  const ImVec4 clear = theme_color_vec4(0x00000000U);
  ImGui::PushStyleColor(ImGuiCol_Header, clear);
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, clear);
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, clear);
  walk_entity_hierarchy(
      *editor_session().world, kMaxHierarchyDrawDepth,
      [&pending](runtime::Entity entity, std::size_t,
                 bool hasChildren) noexcept {
        return draw_entity_row(entity, hasChildren, pending);
      },
      [](runtime::Entity) noexcept { ImGui::TreePop(); });
  ImGui::PopStyleColor(3);
  list->ChannelsMerge();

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

/// The Entities panel's one creation button, as Unity's Hierarchy has its
/// "+": it opens the menu right-clicking the panel's empty space opens, so
/// a newcomer finds creation without knowing to right-click.
static void draw_create_button() noexcept {
  ImGui::Separator();
  ImGui::BeginDisabled(!world_is_editable());
  if (ImGui::Button("+ Create")) {
    ImGui::OpenPopup("entities_create_menu");
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("Create an entity (also on right-click in the "
                      "panel's empty space)");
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

  draw_create_button();
  ImGui::End();
}

} // namespace engine::editor

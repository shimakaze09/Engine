// Implements the main menu bar's menus (editor_main_menus.h).

#include "editor_main_menus.h"

#include "editor_about.h"
#include "editor_asset_documents.h"
#include "editor_entity_menus.h"
#include "editor_facet_menus.h"
#include "editor_facet_properties.h"
#include "editor_facet_tooltip.h"
#include "editor_panel_windows.h"
#include "editor_play_recording_menu.h"
#include "editor_project_hub.h"
#include "editor_reference_pickers.h"
#include "editor_scene_document.h"
#include "editor_scene_templates.h"
#include "editor_session.h"
#include "editor_shortcuts.h"

#include "engine/core/cvar.h"
#include "engine/engine_config.h"

#include "imgui.h"

#include <cstddef>
#include <cstdio>
#include <initializer_list>

namespace engine::editor {

namespace {

/// File > New Scene from Template: the built-in template, then the
/// project's own. Read only while the menu is open, so a template added on
/// disk shows the next time it opens.
void draw_template_menu() noexcept {
  if (!begin_menu(Symbol::Template, "New Scene from Template",
                  world_can_load_scene())) {
    return;
  }
  static SceneTemplate templates[kMaxSceneTemplates];
  const std::size_t count = list_scene_templates(templates, kMaxSceneTemplates);
  bool projectHeading = false;
  for (std::size_t i = 0U; i < count; ++i) {
    if (!templates[i].builtIn && !projectHeading) {
      group_heading("Project Templates");
      projectHeading = true;
    }
    ImGui::PushID(static_cast<int>(i));
    if (menu_item(templates[i].label)) {
      request_scene_new_from_template(templates[i].path);
    }
    show_item_tooltip("%s", templates[i].builtIn
                                ? "A camera and a light, as a new project "
                                  "starts"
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
void draw_recent_scenes_menu() noexcept {
  const std::size_t recentCount = recent_scene_count();
  if (!begin_menu(Symbol::Clock, "Recent Scenes",
                  world_can_load_scene() && (recentCount > 0U))) {
    return;
  }
  for (std::size_t i = 0U; i < recentCount; ++i) {
    const char *entry = recent_scene_at(i);
    char path[kMaxDocumentPathLength] = {};
    const bool resolved = recent_scene_os_path(entry, path, sizeof(path));
    ImGui::PushID(static_cast<int>(i));
    if (menu_item(entry, nullptr, false, resolved)) {
      request_scene_open(path);
    }
    if (resolved && ImGui::IsItemHovered()) {
      show_tooltip("%s", path);
    }
    ImGui::PopID();
  }
  ImGui::EndMenu();
}

/// File > Save, which names the asset it would save while that is not the
/// scene.
void draw_save_item() noexcept {
  const AssetDocumentRef asset = asset_document_save_target();
  if (asset.document == nullptr) {
    editor_action_menu_item(EditorAction::SaveScene);
    return;
  }
  char label[96] = {};
  std::snprintf(label, sizeof(label), "Save %.80s",
                path_leaf(asset.document->virtualPath));
  if (menu_item(editor_action_symbol(EditorAction::SaveScene), label,
                editor_shortcut_text(EditorAction::SaveScene))) {
    static_cast<void>(run_editor_action(EditorAction::SaveScene));
  }
}

/// The File menu. Every item's label, chord and enabled state come from
/// the action table. Replacing or exporting the world stays available
/// after a failed Stop restore; only saving in place needs the editable
/// world.
void draw_file_menu() noexcept {
  if (!begin_bar_menu("File")) {
    return;
  }
  editor_action_menu_item(EditorAction::NewScene);
  draw_template_menu();
  editor_action_menu_item(EditorAction::OpenScene);
  draw_recent_scenes_menu();
  ImGui::Separator();
  draw_save_item();
  editor_action_menu_item(EditorAction::SaveSceneAs);
  ImGui::Separator();
  // Leaving the project ends this run: the executable opens the next
  // one, or the hub, once any unsaved document is resolved.
  if (menu_item(Symbol::Folder, "Open Project...")) {
    project_hub_request_open_dialog();
  }
  if (menu_item("Close Project")) {
    project_hub_close_project();
  }
  show_item_tooltip("Back to the project list");
  ImGui::Separator();
  editor_action_menu_item(EditorAction::Exit);
  ImGui::EndMenu();
}

/// A menu item that opens the settings window a bool console variable
/// shows, checked while it is open, and closes it again.
void settings_window_item(Symbol symbol, const char *label, const char *cvar,
                          bool enabled = true) noexcept {
  const bool shown = core::cvar_get_bool(cvar, false);
  if (menu_item(symbol, label, nullptr, shown, enabled)) {
    static_cast<void>(core::cvar_set_bool(cvar, !shown));
  }
}

/// The Edit menu: history, clipboard and selection edits, play, recording
/// and the screenshot, then Project Settings and Preferences, which sit
/// under Edit as in Unity; no reference editor has a top-level Settings
/// menu.
void draw_edit_menu() noexcept {
  if (!begin_bar_menu("Edit")) {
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
  settings_window_item(Symbol::Gear, "Project Settings...",
                       "editor.show_project_settings", has_open_project());
  editor_action_menu_item(
      EditorAction::Preferences,
      core::cvar_get_bool("editor.show_preferences", false));
  ImGui::EndMenu();
}

/// Unity's GameObject menu: what the Entities panel's + offers.
void draw_entity_menu() noexcept {
  if (!begin_bar_menu("Entity")) {
    return;
  }
  static_cast<void>(run_entity_menu_choice(draw_creation_menu_items(),
                                           EntitySpawnPlacement{}));
  ImGui::EndMenu();
}

/// The Window menu: a row per dockable panel, checked while its contents
/// are on screen. Choosing one that is closed or behind another tab shows
/// it; choosing one that is on screen closes it.
void draw_window_menu() noexcept {
  if (!begin_bar_menu("Window")) {
    return;
  }
  for (std::size_t i = 0U; i < kEditorPanelCount; ++i) {
    const auto panel = static_cast<EditorPanel>(i);
    const PanelWindow &row = panel_window(panel);
    const bool onScreen = panel_on_screen(panel);
    if (!menu_item(row.symbol, row.name, nullptr, onScreen)) {
      continue;
    }
    if (onScreen) {
      hide_panel(panel);
    } else {
      show_panel(panel);
    }
  }
  ImGui::Separator();
  editor_action_menu_item(EditorAction::ResetLayout);
  ImGui::EndMenu();
}

} // namespace

void draw_main_menus() noexcept {
  draw_file_menu();
  draw_edit_menu();
  draw_entity_menu();
  draw_window_menu();
  bool openAbout = false;
  if (begin_bar_menu("Help")) {
    openAbout = menu_item(Symbol::Info, "About");
    ImGui::EndMenu();
  }
  if (openAbout) {
    open_about();
  }
  draw_about();
}

} // namespace engine::editor

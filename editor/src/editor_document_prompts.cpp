// Implements the questions asked before a document's work would be lost
// (editor_document_prompts.h).

#include "editor_document_prompts.h"

#include <cstddef>
#include <cstdio>

#include "imgui.h"

#include "editor_asset_document.h"
#include "editor_asset_documents.h"
#include "editor_asset_index.h"
#include "editor_autosave.h"
#include "editor_dialog.h"
#include "editor_scene_document.h"
#include "editor_symbols.h"
#include "editor_theme.h"

namespace engine::editor {

namespace {

/// Starts `dialog`, opening its popup when it is not open yet.
bool begin_open_dialog(const Dialog &dialog) noexcept {
  if (!ImGui::IsPopupOpen(dialog.id)) {
    ImGui::OpenPopup(dialog.id);
  }
  return begin_dialog(dialog);
}

/// Every unsaved document the prompt stands for, one to a line: the scene,
/// then each asset document as its kind and path.
void draw_unsaved_documents() noexcept {
  if (scene_document_is_dirty()) {
    ImGui::BulletText("%s", scene_document_display_name());
  }
  AssetDocumentRef documents[kEditorAssetDocumentCount] = {};
  const std::size_t count =
      editor_asset_documents(documents, kEditorAssetDocumentCount);
  for (std::size_t i = 0U; i < count; ++i) {
    if (asset_document_is_dirty(*documents[i].document,
                                *documents[i].history)) {
      ImGui::BulletText("%s %s", documents[i].kind,
                        documents[i].document->virtualPath);
    }
  }
}

/// The question New, Open and leaving ask while something is unsaved.
void draw_unsaved_changes_prompt() noexcept {
  if (!scene_document_prompt_open()) {
    return;
  }
  // The prompt names every document it stands for, so Save and Discard read
  // as decisions about exactly those.
  const bool several = scene_document_prompt_covers_assets();
  char title[256] = {};
  std::snprintf(title, sizeof(title),
                several ? "Save your changes?" : "Save changes to \"%s\"?",
                scene_document_display_name());
  Dialog dialog{};
  dialog.id = "Unsaved Changes###scene_unsaved_prompt";
  dialog.title = title;
  dialog.symbol = Symbol::Save;
  if (!begin_open_dialog(dialog)) {
    return;
  }
  if (several) {
    ImGui::TextUnformatted("These have changes that are not saved:");
    draw_unsaved_documents();
  }
  ImGui::TextUnformatted("If you discard them, what you changed since the "
                         "last save is lost.");
  dialog_error(scene_document_last_error());
  constexpr DialogButton kButtons[] = {
      {"Discard", DialogButtonRole::Loses, nullptr},
      {"Cancel", DialogButtonRole::Cancel, nullptr},
      {"Save", DialogButtonRole::Main, nullptr},
  };
  switch (dialog_buttons(kButtons)) {
  case 0:
    ImGui::CloseCurrentPopup();
    scene_document_prompt_choose_discard();
    break;
  case 1:
    ImGui::CloseCurrentPopup();
    scene_document_prompt_choose_cancel();
    break;
  case 2:
    scene_document_prompt_choose_save();
    break;
  default:
    break;
  }
  if (!scene_document_prompt_open()) {
    ImGui::CloseCurrentPopup();
  }
  end_dialog();
}

/// The offer the first frame of a session makes when the last one did not
/// end cleanly and left an unsaved copy. The startup scene waits for it.
void draw_recovery_prompt() noexcept {
  const AutosaveRecord *record = autosave_pending_recovery();
  if (record == nullptr) {
    return;
  }
  Dialog dialog{};
  dialog.id = "Recover Unsaved Work###autosave_recovery";
  dialog.title = "Recover your unsaved work?";
  dialog.symbol = Symbol::Clock;
  dialog.width = 500.0F;
  if (!begin_open_dialog(dialog)) {
    return;
  }
  // The name leads, where a line cannot break inside it.
  ImGui::Text("%s had unsaved changes when the editor stopped unexpectedly. "
              "A copy from %s%s was kept.",
              record->sceneName, record->savedAt,
              record->beforePlay ? ", as the scene was before Play," : "");
  if (record->scenePath[0] != '\0') {
    char project[kMaxAssetIndexPath] = {};
    const bool inProject =
        asset_virtual_path(record->scenePath, project, sizeof(project));
    ImGui::TextDisabled("Scene: %s", inProject ? project : record->scenePath);
  }
  ImGui::TextDisabled("Copy: %s", record->file);
  dialog_error(autosave_recovery_error());
  constexpr DialogButton kButtons[] = {
      {"Discard", DialogButtonRole::Loses,
       "Open the project as usual. The copy stays on disk until a later "
       "autosave replaces it."},
      {"Inspect", DialogButtonRole::Other,
       "Open the copy as an untitled scene, to look at or Save As elsewhere. "
       "The scene's file is unchanged."},
      {"Recover", DialogButtonRole::Main,
       "Open the copy as the scene, unsaved. Save replaces the scene's file; "
       "until then it is unchanged."},
  };
  constexpr RecoveryChoice kChoices[] = {RecoveryChoice::Discard,
                                         RecoveryChoice::Inspect,
                                         RecoveryChoice::Recover};
  const int pressed = dialog_buttons(kButtons);
  if (pressed != kNoDialogButton) {
    static_cast<void>(autosave_choose_recovery(kChoices[pressed]));
  }
  if (!autosave_recovery_pending()) {
    ImGui::CloseCurrentPopup();
  }
  end_dialog();
}

/// The question a Save asks when the scene's file changed on disk since it
/// was opened or last saved, as Unity asks about a scene modified outside
/// the editor.
void draw_disk_conflict_prompt() noexcept {
  if (!scene_document_conflict_open()) {
    return;
  }
  Dialog dialog{};
  dialog.id = "File Changed on Disk###scene_disk_conflict";
  dialog.title = "The file changed on disk";
  dialog.symbol = Symbol::Warn;
  dialog.tone = ThemeTone::Warning;
  dialog.width = 500.0F;
  if (!begin_open_dialog(dialog)) {
    return;
  }
  ImGui::TextUnformatted(scene_document_last_error());
  ImGui::TextUnformatted("Save As keeps both. Overwrite replaces the file "
                         "with your edits. Reload discards your edits and "
                         "opens the file as it is now.");
  constexpr DialogButton kButtons[] = {
      {"Reload", DialogButtonRole::Loses, "Your edits are lost"},
      {"Overwrite", DialogButtonRole::Loses,
       "The other program's changes are lost"},
      {"Cancel", DialogButtonRole::Cancel, nullptr},
      {"Save As...", DialogButtonRole::Main, nullptr},
  };
  constexpr void (*kChoices[])() noexcept = {
      &scene_document_conflict_choose_reload,
      &scene_document_conflict_choose_overwrite,
      &scene_document_conflict_choose_cancel,
      &scene_document_conflict_choose_save_as};
  const int pressed = dialog_buttons(kButtons);
  if (pressed != kNoDialogButton) {
    ImGui::CloseCurrentPopup();
    kChoices[pressed]();
  }
  if (!scene_document_conflict_open()) {
    ImGui::CloseCurrentPopup();
  }
  end_dialog();
}

} // namespace

void draw_document_prompts() noexcept {
  draw_unsaved_changes_prompt();
  draw_disk_conflict_prompt();
  draw_recovery_prompt();
}

} // namespace engine::editor

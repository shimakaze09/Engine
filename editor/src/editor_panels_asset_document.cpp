// Implements the asset editor panel parts declared in
// editor_panels_asset_document.h.

#include "editor_panels_asset_document.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include <cstdio>

#include "editor_dialog.h"
#include "editor_theme.h"

namespace engine::editor {

void track_asset_document_undo_target(AssetDocument &document) noexcept {
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    document.undoTarget = true;
  } else if (ImGui::IsWindowFocused(ImGuiFocusedFlags_AnyWindow) &&
             !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
    document.undoTarget = false;
  }
}

void draw_asset_document_save_row(const AssetDocumentRef &ref) noexcept {
  AssetDocument &document = *ref.document;
  if (ImGui::Button("Save")) {
    static_cast<void>(
        asset_document_save(document, *ref.history, ref.ops, false));
  }
  ImGui::SameLine();
  if (ImGui::Button("Reload from Disk")) {
    static_cast<void>(asset_document_reload(document, ref.ops));
  }
  if (document.diskConflict) {
    ImGui::SameLine();
    if (ImGui::Button("Overwrite")) {
      static_cast<void>(
          asset_document_save(document, *ref.history, ref.ops, true));
    }
  }
  if (document.lastSaveError[0] != '\0') {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s",
                       document.lastSaveError);
  }
}

void draw_asset_document_prompt(const AssetDocumentRef &ref,
                                const char *popupId) noexcept {
  AssetDocument &document = *ref.document;
  if (!document.unsavedPromptOpen) {
    return;
  }
  if (!ImGui::IsPopupOpen(popupId)) {
    ImGui::OpenPopup(popupId);
  }
  char title[96] = {};
  std::snprintf(title, sizeof(title), "Save changes to this %s?", ref.kind);
  Dialog dialog{};
  dialog.id = popupId;
  dialog.title = title;
  dialog.symbol = Symbol::Save;
  if (!begin_dialog(dialog)) {
    return;
  }
  ImGui::TextUnformatted(document.virtualPath);
  ImGui::TextUnformatted("If you discard them, what you changed since the "
                         "last save is lost.");
  dialog_error(document.lastSaveError);
  constexpr DialogButton kButtons[] = {
      {"Discard", DialogButtonRole::Loses, nullptr},
      {"Cancel", DialogButtonRole::Cancel, nullptr},
      {"Save", DialogButtonRole::Main, nullptr},
  };
  switch (dialog_buttons(kButtons)) {
  case 0:
    ImGui::CloseCurrentPopup();
    asset_document_prompt_discard(document, ref.ops);
    break;
  case 1:
    ImGui::CloseCurrentPopup();
    asset_document_prompt_cancel(document);
    break;
  case 2:
    asset_document_prompt_save(document, *ref.history, ref.ops);
    break;
  default:
    break;
  }
  if (!document.unsavedPromptOpen) {
    ImGui::CloseCurrentPopup();
  }
  end_dialog();
}

} // namespace engine::editor

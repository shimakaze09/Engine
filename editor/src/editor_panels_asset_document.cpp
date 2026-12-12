// Implements the asset editor panel parts declared in
// editor_panels_asset_document.h.

#include "editor_panels_asset_document.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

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
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  if (viewport != nullptr) {
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5F, 0.5F));
  }
  if (!ImGui::BeginPopupModal(popupId, nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }
  ImGui::Text("Save changes to %s \"%s\" before continuing?", ref.kind,
              document.virtualPath);
  if (document.lastSaveError[0] != '\0') {
    ImGui::TextColored(theme_tone_color(ThemeTone::Danger), "%s",
                       document.lastSaveError);
  }
  if (ImGui::Button("Save")) {
    asset_document_prompt_save(document, *ref.history, ref.ops);
  }
  ImGui::SameLine();
  if (ImGui::Button("Discard")) {
    ImGui::CloseCurrentPopup();
    asset_document_prompt_discard(document, ref.ops);
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    ImGui::CloseCurrentPopup();
    asset_document_prompt_cancel(document);
  }
  if (!document.unsavedPromptOpen) {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

} // namespace engine::editor

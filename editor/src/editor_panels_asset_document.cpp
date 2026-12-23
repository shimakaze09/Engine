// Implements the asset editor window parts declared in
// editor_panels_asset_document.h.

#include "editor_panels_asset_document.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>

#include "editor_dialog.h"
#include "editor_entity_symbol.h"
#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"
#include "editor_panel_windows.h"
#include "editor_reference_pickers.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "editor_theme.h"
#include "engine/content/asset_metadata.h"

namespace engine::editor {

namespace {

void track_undo_target(AssetDocument &document) noexcept {
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    document.undoTarget = true;
  } else if (ImGui::IsWindowFocused(ImGuiFocusedFlags_AnyWindow) &&
             !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
    document.undoTarget = false;
  }
}

/// The room between the bar's two lines.
float bar_line_gap() noexcept { return editor_px(3.0F); }

/// The bar's height: the file's name over its folder.
float bar_height() noexcept {
  return (ImGui::GetFontSize() * 2.0F) + bar_line_gap();
}

/// The asset at the bar's left, in `width` pixels: its symbol, its file's
/// name with a dot after it while `dirty`, and its folder under them. The
/// whole path shows on hover.
void draw_bar_asset(const AssetDocument &document, bool dirty,
                    float width) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float height = bar_height();
  ImGui::Dummy(ImVec2(std::max(width, editor_px(1.0F)), height));
  show_item_tooltip("%s", document.virtualPath);
  ImDrawList *list = ImGui::GetWindowDrawList();
  const float glyph = editor_px(20.0F);
  draw_symbol(
      list,
      asset_type_symbol(content::classify_asset_path(document.virtualPath).tag),
      ImVec2(at.x, at.y + ((height - glyph) * 0.5F)), glyph,
      theme_color_u32(tokens.icon));
  const float x = at.x + glyph + editor_px(10.0F);
  const float dot = editor_px(3.0F);
  const float dotRoom = editor_px(8.0F) + dot;
  const char *name = path_leaf(document.virtualPath);
  push_title_font();
  const float end = draw_cut_text(name, nullptr, ImVec2(x, at.y),
                                  at.x + width - (dirty ? dotRoom : 0.0F),
                                  theme_color_vec4(tokens.text));
  pop_title_font();
  if (dirty) {
    list->AddCircleFilled(ImVec2(end + editor_px(5.0F) + dot,
                                 at.y + (ImGui::GetFontSize() * 0.5F)),
                          dot, theme_color_u32(tokens.textSecondary));
    ImGui::LogText(" (edited)");
  }
  const char *slash =
      (name > document.virtualPath) ? (name - 1) : document.virtualPath;
  static_cast<void>(
      draw_cut_text(document.virtualPath, slash,
                    ImVec2(x, at.y + ImGui::GetFontSize() + bar_line_gap()),
                    at.x + width, theme_color_vec4(tokens.textTertiary)));
}

/// Whether one of the window's controls is in use, a field typed in say.
bool window_in_use() noexcept {
  const ImGuiWindow *used = GImGui->ActiveIdWindow;
  return (GImGui->ActiveId != 0U) && (used != nullptr) &&
         (used->RootWindow == ImGui::GetCurrentWindow()->RootWindow);
}

/// The bar's Save, in the accent while there is something to save. What is
/// being typed is an edit only once the field lets it go, which the press on
/// Save itself makes it do: so the button takes a press then too, and saves
/// on the release, by when the edit is there or there was none.
void draw_bar_save(const AssetDocumentRef &ref, bool dirty, float width,
                   const char *hint) noexcept {
  const bool ready = dirty || window_in_use();
  ImGui::BeginDisabled(!ready);
  if (primary_button("Save", ImVec2(width, 0.0F)) && dirty) {
    static_cast<void>(
        asset_document_save(*ref.document, *ref.history, ref.ops, false));
  }
  ImGui::EndDisabled();
  char save[32] = {};
  show_item_tooltip("%s%s%s",
                    ready ? action_tooltip(save, sizeof(save), "Save",
                                           EditorAction::SaveScene)
                          : "Nothing to save",
                    (ready && (hint[0] != '\0')) ? "\n" : "",
                    ready ? hint : "");
}

/// The bar: the asset at the left, Reload and Save at the right.
void draw_bar(const AssetDocumentRef &ref, const char *saveHint) noexcept {
  const bool dirty = asset_document_is_dirty(*ref.document, *ref.history);
  const float frame = ImGui::GetFrameHeight();
  const float gap = ImGui::GetStyle().ItemSpacing.x;
  const float save = editor_px(64.0F);
  const float buttons = frame + gap + save;
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 at = ImGui::GetCursorPos();
  draw_bar_asset(*ref.document, dirty, width - buttons - (gap * 2.0F));
  const ImVec2 below = ImGui::GetCursorPos();
  ImGui::SetCursorPos(
      ImVec2(at.x + width - buttons, at.y + ((bar_height() - frame) * 0.5F)));
  SymbolButton reload{};
  reload.id = "##reload";
  reload.symbol = Symbol::Loop;
  reload.tooltip = "Reload from Disk";
  if (symbol_button(reload)) {
    static_cast<void>(asset_document_reload(*ref.document, ref.ops));
  }
  ImGui::SameLine();
  draw_bar_save(ref, dirty, save, saveHint);
  ImGui::SetCursorPos(below);
}

/// Why the last save or reload stopped, under the bar, with the two ways on
/// from a file that changed on disk.
void draw_problem(const AssetDocumentRef &ref) noexcept {
  AssetDocument &document = *ref.document;
  if (document.lastSaveError[0] == '\0') {
    return;
  }
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Danger));
  ImGui::TextWrapped("%s", document.lastSaveError);
  ImGui::PopStyleColor();
  if (!document.diskConflict) {
    return;
  }
  if (ImGui::Button("Reload from Disk")) {
    static_cast<void>(asset_document_reload(document, ref.ops));
  }
  show_item_tooltip("Reads the file again; Undo brings the edits back");
  ImGui::SameLine();
  if (ImGui::Button("Overwrite")) {
    static_cast<void>(
        asset_document_save(document, *ref.history, ref.ops, true));
  }
  show_item_tooltip("Writes the edits over what the file holds now");
}

} // namespace

bool begin_asset_editor(const AssetEditorWindow &window,
                        const AssetDocumentRef &ref, bool *stayOpen) noexcept {
  place_window_beside_inspector(
      ImVec2(editor_px(window.size.x), editor_px(window.size.y)));
  const bool visible = ImGui::Begin(window.title, stayOpen);
  track_undo_target(*ref.document);
  if (!visible) {
    return false;
  }
  draw_bar(ref, window.saveHint);
  draw_problem(ref);
  if (!ref.document->found) {
    char title[96] = {};
    std::snprintf(title, sizeof(title), "This %s could not be opened",
                  ref.kind);
    empty_state(Symbol::Error, title,
                "The Log says why. Reload from Disk reads it again.");
    return false;
  }
  return true;
}

void end_asset_editor() noexcept { ImGui::End(); }

void begin_asset_editor_body(const AssetDocument &document) noexcept {
  ImGuiWindow *window = ImGui::GetCurrentWindow();
  const float top = window->DC.CursorPos.y;
  const ImRect inner = window->InnerRect;
  window->DrawList->AddLine(ImVec2(inner.Min.x, top), ImVec2(inner.Max.x, top),
                            theme_color_u32(current_theme_tokens().hairline),
                            editor_px(1.0F));
  ImGuiStorage &storage = window->StateStorage;
  const ImGuiID key = ImHashStr("##shown_document", 0U, window->ID);
  const auto shown =
      static_cast<int>(ImHashStr(document.virtualPath, 0U, window->ID));
  if (window->Appearing || (storage.GetInt(key, 0) != shown)) {
    storage.SetInt(key, shown);
    ImGui::SetNextWindowScroll(ImVec2(0.0F, 0.0F));
  }
  // To the window's edges, past its padding, which the body has itself: the
  // scroll bar then stands at the edge, as an undivided window's does.
  window->DC.CursorPos = ImVec2(inner.Min.x, top + editor_px(1.0F));
  const ImVec2 size(
      inner.GetWidth(),
      std::max(inner.Max.y - window->DC.CursorPos.y, ImGui::GetFrameHeight()));
  ImGui::BeginChild("##body", size, ImGuiChildFlags_AlwaysUseWindowPadding);
}

void end_asset_editor_body() noexcept {
  ImGui::EndChild();
  // The body lies over the window's padding, which counted as content would
  // make the window itself scroll. The room is measured from the window's
  // size: its work rectangle never falls below the last frame's content, so
  // a window made smaller would keep scrolling.
  ImGuiWindow *window = ImGui::GetCurrentWindow();
  const ImVec2 start = window->DC.CursorStartPos;
  const ImRect inner = window->InnerRect;
  window->DC.CursorMaxPos.x =
      std::min(window->DC.CursorMaxPos.x,
               start.x + inner.GetWidth() - (window->WindowPadding.x * 2.0F));
  window->DC.CursorMaxPos.y =
      std::min(window->DC.CursorMaxPos.y,
               start.y + inner.GetHeight() - (window->WindowPadding.y * 2.0F));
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

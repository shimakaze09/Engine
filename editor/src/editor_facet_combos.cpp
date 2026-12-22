// Implements Facet's drop-down fields (editor_facet_combos.h).

#include "editor_facet_combos.h"

#include "editor_facet_menus.h"
#include "editor_facet_tooltip.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "imgui_internal.h"

#include <cstring>

namespace engine::editor {

namespace {

/// The chevron's side, at the current font.
float chevron_side() noexcept { return ImGui::GetFontSize() * 0.75F; }

} // namespace

float combo_chevron_room() noexcept {
  return chevron_side() + (ImGui::GetStyle().FramePadding.x * 2.0F);
}

bool begin_combo(const char *id, const char *preview,
                 ImGuiComboFlags flags) noexcept {
  // The frame is measured before ImGui begins the menu, which would make
  // the menu the current window; the face goes on the field's own window.
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const ImVec2 max(min.x + ImGui::CalcItemWidth(),
                   min.y + ImGui::GetFrameHeight());
  const bool open =
      ImGui::BeginCombo(id, "", flags | ImGuiComboFlags_NoArrowButton);
  const float glyph = chevron_side();
  const float pad = ImGui::GetStyle().FramePadding.x;
  const float chevron = max.x - pad - glyph;
  draw_symbol(list, Symbol::ChevronDown,
              ImVec2(chevron, min.y + ((max.y - min.y - glyph) * 0.5F)), glyph,
              theme_color_u32(current_theme_tokens().icon));
  if (preview == nullptr) {
    return open;
  }
  const float left = min.x + pad;
  const float right = chevron - editor_px(4.0F);
  const ImVec2 size = ImGui::CalcTextSize(preview);
  ImGui::RenderTextEllipsis(
      list, ImVec2(left, min.y + ImGui::GetStyle().FramePadding.y),
      ImVec2(right, max.y), right, preview, preview + std::strlen(preview),
      &size);
  if (!open && (size.x > (right - left)) &&
      ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
    show_tooltip("%s", preview);
  }
  return open;
}

bool choice_item(Symbol symbol, const char *label, bool chosen) noexcept {
  const bool clicked = menu_item(symbol, label, nullptr, chosen);
  if (chosen) {
    ImGui::SetItemDefaultFocus();
  }
  return clicked;
}

bool choice_item(const char *label, bool chosen) noexcept {
  return choice_item(Symbol::Count, label, chosen);
}

bool combo(const char *id, int *index, const char *const *names,
           int count) noexcept {
  const bool valid = (*index >= 0) && (*index < count);
  bool changed = false;
  if (!begin_combo(id, valid ? names[*index] : "")) {
    return false;
  }
  for (int i = 0; i < count; ++i) {
    ImGui::PushID(i);
    if (choice_item(names[i], i == *index) && (i != *index)) {
      *index = i;
      changed = true;
    }
    ImGui::PopID();
  }
  ImGui::EndCombo();
  return changed;
}

} // namespace engine::editor

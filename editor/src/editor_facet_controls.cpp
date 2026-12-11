// Implements Facet's shared controls (editor_facet_controls.h).

#include "editor_facet_controls.h"

#include "editor_session.h"
#include "editor_theme.h"

#include "imgui_internal.h"

#include <algorithm>

namespace engine::editor {

bool symbol_button(const SymbolButton &button) noexcept {
  const float side = ImGui::GetFrameHeight();
  const ImVec2 min = ImGui::GetCursorScreenPos();
  if (!button.enabled) {
    ImGui::BeginDisabled();
  }
  const bool clicked = ImGui::InvisibleButton(
      button.id, ImVec2(side, side), ImGuiButtonFlags_MouseButtonLeft);
  const bool hovered = ImGui::IsItemHovered();
  const bool held = ImGui::IsItemActive();
  if (!button.enabled) {
    ImGui::EndDisabled();
  }
  const ThemeTokens &t = current_theme_tokens();
  const AccentColors a = current_accent_colors();
  ThemeColor fill = 0x00000000U;
  ThemeColor ink = t.icon;
  if (!button.enabled) {
    ink = t.textTertiary;
  } else if (held) {
    fill = t.segmentOn;
  } else if (button.on) {
    fill = a.soft;
  } else if (hovered) {
    fill = t.hover;
  }
  if (button.enabled && (button.on || button.primary)) {
    ink = a.text;
  }
  const ImVec2 max(min.x + side, min.y + side);
  ImDrawList *list = ImGui::GetWindowDrawList();
  if ((fill & 0xFFU) != 0U) {
    list->AddRectFilled(min, max, theme_color_u32(fill),
                        ImGui::GetStyle().FrameRounding);
  }
  // The symbol keeps Facet's 16 at scale 1 inside the frame's padding.
  const float glyph = std::min(editor_px(16.0F),
                               side - (ImGui::GetStyle().FramePadding.y * 2.0F));
  ImVec4 inkColor = theme_color_vec4(ink);
  inkColor.w *= button.enabled ? 1.0F : 0.6F;
  draw_symbol(list, button.symbol,
              ImVec2(min.x + ((side - glyph) * 0.5F),
                     min.y + ((side - glyph) * 0.5F)),
              glyph, ImGui::ColorConvertFloat4ToU32(inkColor));
  if ((button.tooltip != nullptr) && (button.tooltip[0] != '\0')) {
    ImGui::SetItemTooltip("%s", button.tooltip);
  }
  return clicked && button.enabled;
}

namespace {

/// The capsule being drawn: its draw list, split so its backing lands
/// under the items that were drawn first.
ImDrawList *g_capsuleList = nullptr;

} // namespace

void begin_capsule() noexcept {
  ImDrawList *list = ImGui::GetWindowDrawList();
  if (g_capsuleList != nullptr) {
    return;
  }
  g_capsuleList = list;
  list->ChannelsSplit(2);
  list->ChannelsSetCurrent(1);
  ImGui::BeginGroup();
}

void end_capsule() noexcept {
  if (g_capsuleList == nullptr) {
    return;
  }
  ImGui::EndGroup();
  ImDrawList *list = g_capsuleList;
  g_capsuleList = nullptr;
  const ImGuiStyle &style = ImGui::GetStyle();
  // The inset matches the button's rounding step down, so a button's
  // corner sits concentric inside the capsule's.
  const float inset = editor_px(3.0F);
  const ImVec2 min(ImGui::GetItemRectMin().x - inset,
                   ImGui::GetItemRectMin().y - inset);
  const ImVec2 max(ImGui::GetItemRectMax().x + inset,
                   ImGui::GetItemRectMax().y + inset);
  const ThemeTokens &t = current_theme_tokens();
  list->ChannelsSetCurrent(0);
  list->AddRectFilled(min, max, theme_color_u32(t.raised),
                      style.FrameRounding + inset);
  list->AddRect(min, max, theme_color_u32(t.hairline),
                style.FrameRounding + inset);
  list->ChannelsMerge();
}

void toolbar_rule() noexcept {
  const float height = ImGui::GetFrameHeight();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float width = editor_px(9.0F);
  ImGui::Dummy(ImVec2(width, height));
  const float x = at.x + (width * 0.5F);
  ImGui::GetWindowDrawList()->AddLine(
      ImVec2(x, at.y + (height * 0.25F)), ImVec2(x, at.y + (height * 0.75F)),
      theme_color_u32(current_theme_tokens().hairlineStrong), editor_px(1.0F));
}

} // namespace engine::editor

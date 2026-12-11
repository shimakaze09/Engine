// Implements Facet's shared controls (editor_facet_controls.h).

#include "editor_facet_controls.h"

#include "editor_fonts.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "imgui_internal.h"

#include "engine/core/string_util.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdio>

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

void push_title_font(float scale) noexcept {
  ImGui::PushFont(editor_title_font(), ImGui::GetStyle().FontSizeBase * scale);
}

void pop_title_font() noexcept { ImGui::PopFont(); }

void draw_facet_mark(ImDrawList *list, ImVec2 min, float side) noexcept {
  const ImVec2 max(min.x + side, min.y + side);
  list->AddRectFilled(min, max, theme_color_u32(current_accent_colors().base),
                      side * 0.3F);
  const auto p = [&](float u, float v) noexcept {
    return ImVec2(min.x + (u * side), min.y + (v * side));
  };
  // The two facets in the accent's on-colour, the far one fainter.
  const ImU32 on = theme_color_u32(current_accent_colors().onBase);
  const ImU32 faint = (on & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 97);
  list->AddTriangleFilled(p(0.225F, 0.225F), p(0.635F, 0.225F),
                          p(0.225F, 0.635F), faint);
  list->AddTriangleFilled(p(0.775F, 0.775F), p(0.44F, 0.775F),
                          p(0.775F, 0.44F),
                          (on & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 230));
}

bool primary_button(const char *label) noexcept {
  const AccentColors a = current_accent_colors();
  ImVec4 hovered = theme_color_vec4(a.base);
  hovered.w *= 0.86F;
  ImGui::PushStyleColor(ImGuiCol_Button, theme_color_vec4(a.base));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hovered);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme_color_vec4(a.base));
  ImGui::PushStyleColor(ImGuiCol_Text, theme_color_vec4(a.onBase));
  const bool clicked = ImGui::Button(label);
  ImGui::PopStyleColor(4);
  return clicked;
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

bool segment_toggle(const char *label, bool *on) noexcept {
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const ImVec2 size(segment_width(label), ImGui::GetFrameHeight());
  const bool clicked = ImGui::InvisibleButton(label, size);
  const bool hovered = ImGui::IsItemHovered();
  const bool held = ImGui::IsItemActive();
  if (clicked) {
    *on = !*on;
  }
  const ThemeTokens &t = current_theme_tokens();
  const AccentColors a = current_accent_colors();
  ThemeColor fill = 0x00000000U;
  if (held) {
    fill = t.segmentOn;
  } else if (*on) {
    fill = a.soft;
  } else if (hovered) {
    fill = t.hover;
  }
  const ImGuiStyle &style = ImGui::GetStyle();
  ImDrawList *list = ImGui::GetWindowDrawList();
  if ((fill & 0xFFU) != 0U) {
    list->AddRectFilled(min, ImVec2(min.x + size.x, min.y + size.y),
                        theme_color_u32(fill), style.FrameRounding);
  }
  list->AddText(
      ImVec2(min.x + style.FramePadding.x, min.y + style.FramePadding.y),
      theme_color_u32(*on ? a.text : t.textSecondary), label,
      ImGui::FindRenderedTextEnd(label));
  return clicked;
}

float segment_width(const char *label) noexcept {
  return ImGui::CalcTextSize(label, nullptr, true).x +
         (ImGui::GetStyle().FramePadding.x * 2.0F);
}

bool search_field(const char *id, const char *hint, char *text,
                  std::size_t capacity, float width) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float glyph = editor_px(14.0F);
  const ImVec2 min = ImGui::GetCursorScreenPos();
  // ImGui pads a field's text the same on both sides, so the room the
  // symbol takes on the left is also left free on the right.
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x + glyph + editor_px(4.0F),
                             style.FramePadding.y));
  ImGui::SetNextItemWidth(width);
  const bool changed = ImGui::InputTextWithHint(id, hint, text, capacity);
  ImGui::PopStyleVar();
  const float height = ImGui::GetItemRectSize().y;
  draw_symbol(ImGui::GetWindowDrawList(), Symbol::Search,
              ImVec2(min.x + style.FramePadding.x,
                     min.y + ((height - glyph) * 0.5F)),
              glyph, theme_color_u32(current_theme_tokens().textTertiary));
  return changed;
}

int label_pad_spaces(float width) noexcept {
  constexpr int kRun = 64;
  static constexpr char kSpaces[kRun + 1] =
      "                                                                ";
  const float each = ImGui::CalcTextSize(kSpaces).x / static_cast<float>(kRun);
  if ((each <= 0.0F) || (width <= 0.0F)) {
    return 0;
  }
  return std::min(kRun, static_cast<int>(std::ceil(width / each)));
}

void begin_rows() noexcept {
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->ChannelsSplit(2);
  list->ChannelsSetCurrent(1);
  const ImVec4 clear = theme_color_vec4(0x00000000U);
  ImGui::PushStyleColor(ImGuiCol_Header, clear);
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, clear);
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, clear);
}

void row_pill(bool selected) noexcept {
  if (!selected && !ImGui::IsItemHovered()) {
    return;
  }
  const ImVec2 rowMin = ImGui::GetItemRectMin();
  const ImVec2 rowMax = ImGui::GetItemRectMax();
  const ImRect work = ImGui::GetCurrentWindow()->WorkRect;
  const float inset = editor_px(2.0F);
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->ChannelsSetCurrent(0);
  list->AddRectFilled(ImVec2(work.Min.x + inset, rowMin.y),
                      ImVec2(work.Max.x - inset, rowMax.y),
                      theme_color_u32(selected ? current_accent_colors().base
                                               : current_theme_tokens().hover),
                      ImGui::GetStyle().FrameRounding);
  list->ChannelsSetCurrent(1);
}

ImU32 row_ink(bool selected, ThemeColor rest) noexcept {
  return theme_color_u32(selected ? current_accent_colors().onBase : rest);
}

void end_rows() noexcept {
  ImGui::PopStyleColor(3);
  ImGui::GetWindowDrawList()->ChannelsMerge();
}

void begin_property(const char *label, float minValueWidth) noexcept {
  ImGui::PushID(label);
  const char *end = ImGui::FindRenderedTextEnd(label);
  if (end == label) {
    return;
  }
  const ImGuiStyle &style = ImGui::GetStyle();
  const float available = ImGui::GetContentRegionAvail().x;
  // Unity's Inspector gives its labels about two fifths of the row; the
  // bounds keep a narrow panel's values usable and a wide one's labels
  // from drifting away from them.
  const float twoColumn =
      std::clamp(available * 0.4F, editor_px(84.0F), editor_px(160.0F));
  const bool stacked = (available - twoColumn) < minValueWidth;
  const float column = stacked ? available : twoColumn;
  const float height = ImGui::GetFrameHeight();
  const ImVec2 min = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(column, height));
  const bool hovered = ImGui::IsItemHovered();
  const float textMax = min.x + column - style.ItemSpacing.x;
  const ImVec2 size = ImGui::CalcTextSize(label, end);
  ImGui::PushStyleColor(ImGuiCol_Text,
                        theme_color_vec4(current_theme_tokens().textSecondary));
  ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(),
                            ImVec2(min.x, min.y + style.FramePadding.y),
                            ImVec2(textMax, min.y + height), textMax, label,
                            end, &size);
  ImGui::PopStyleColor();
  if (hovered && ((min.x + size.x) > textMax)) {
    ImGui::SetTooltip("%.*s", static_cast<int>(end - label), label);
  }
  if (stacked) {
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + editor_px(12.0F));
  } else {
    ImGui::SameLine(0.0F, 0.0F);
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
}

void end_property() noexcept { ImGui::PopID(); }

void nice_label(const char *name, char *out, std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return;
  }
  out[0] = '\0';
  if (name == nullptr) {
    return;
  }
  const auto upper = [](char c) noexcept { return (c >= 'A') && (c <= 'Z'); };
  const auto lower = [](char c) noexcept { return (c >= 'a') && (c <= 'z'); };
  const auto digit = [](char c) noexcept { return (c >= '0') && (c <= '9'); };
  std::size_t length = 0U;
  const auto put = [&](char c) noexcept {
    if ((length + 1U) < capacity) {
      out[length++] = c;
    }
  };
  bool wordStart = true;
  char previous = '\0';
  for (const char *at = name; *at != '\0'; ++at) {
    const char c = *at;
    if (c == '_') {
      wordStart = length > 0U;
      previous = c;
      continue;
    }
    // A capital starts a word after a lower-case letter, and ends an
    // acronym when a lower-case letter follows it; a number starts one
    // after a letter, and keeps a capital after it ("speed2D" reads
    // "Speed 2D").
    const bool capitalBreak =
        upper(c) && (lower(previous) || (upper(previous) && lower(at[1])));
    const bool numberBreak = digit(c) && (lower(previous) || upper(previous));
    if ((length > 0U) && (wordStart || capitalBreak || numberBreak)) {
      put(' ');
    }
    put(((length == 0U) || wordStart) ? core::ascii_upper(c) : c);
    wordStart = false;
    previous = c;
  }
  out[length] = '\0';
}

namespace {

/// The glyph a section header's symbol is drawn at.
float header_glyph() noexcept { return editor_px(16.0F); }

/// The label a section header shows: spaces that clear its chevron and
/// symbol, then `label`, then "###" and `label` again, so the padding never
/// changes which state is read. A label too long for `out` is shown
/// unpadded rather than cut, since a cut label would read another
/// section's state.
const char *padded_header_label(const char *label, char *out,
                                std::size_t size) noexcept {
  // A framed leaf draws its label from the frame's padding, where an arrow
  // would be; the chevron takes that slot, the symbol follows a padding
  // later, and the label's leading spaces clear both.
  const float labelOffset = ImGui::GetFontSize() +
                            ImGui::GetStyle().FramePadding.x + header_glyph() +
                            editor_px(6.0F);
  const int pad = label_pad_spaces(labelOffset);
  const int written =
      std::snprintf(out, size, "%*s%s###%s", pad, "", label, label);
  return ((written >= 0) && (static_cast<std::size_t>(written) < size))
             ? out
             : label;
}

/// Draws the header just drawn's hairline, its chevron and its symbol,
/// from the cursor x the header started at.
void draw_header_marks(float cursorX, Symbol symbol, bool open) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const ThemeTokens &t = current_theme_tokens();
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  const float height = max.y - min.y;
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->AddLine(ImVec2(min.x, min.y), ImVec2(max.x, min.y),
                theme_color_u32(t.hairline));
  const float chevronSlot = ImGui::GetFontSize();
  const float chevronX = cursorX + style.FramePadding.x;
  const float chevron = chevronSlot * 0.75F;
  draw_symbol(list, open ? Symbol::ChevronDown : Symbol::ChevronRight,
              ImVec2(chevronX + ((chevronSlot - chevron) * 0.5F),
                     min.y + ((height - chevron) * 0.5F)),
              chevron, theme_color_u32(t.textTertiary));
  const float glyph = header_glyph();
  draw_symbol(list, symbol,
              ImVec2(chevronX + chevronSlot + style.FramePadding.x,
                     min.y + ((height - glyph) * 0.5F)),
              glyph, theme_color_u32(t.icon));
}

} // namespace

bool section_header(const char *label, Symbol symbol,
                    bool defaultOpen) noexcept {
  // The label in the title face, measured in it too, so its padding clears
  // the symbol exactly.
  push_title_font();
  char shown[256] = {};
  const char *text = padded_header_label(label, shown, sizeof(shown));
  ImGuiStorage *storage = ImGui::GetStateStorage();
  const ImGuiID id = ImGui::GetID(text);
  bool open = storage->GetBool(id, defaultOpen);

  const ThemeTokens &t = current_theme_tokens();
  ImGui::PushStyleColor(ImGuiCol_Header, theme_color_vec4(0x00000000U));
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, theme_color_vec4(t.hover));
  ImGui::PushStyleColor(ImGuiCol_HeaderActive,
                        theme_color_vec4(t.segmentOn));
  // A framed leaf: ImGui draws the row and the label, and opening is ours.
  // The label is placed from the cursor, while the frame reaches a little
  // past it.
  const float cursorX = ImGui::GetCursorScreenPos().x;
  static_cast<void>(ImGui::TreeNodeEx(
      text, ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_Leaf |
                 ImGuiTreeNodeFlags_NoTreePushOnOpen |
                 ImGuiTreeNodeFlags_SpanAvailWidth |
                 ImGuiTreeNodeFlags_AllowOverlap));
  pop_title_font();
  ImGui::PopStyleColor(3);
  if (ImGui::IsItemClicked(ImGuiMouseButton_Left) ||
      (ImGui::IsItemFocused() &&
       (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
        ImGui::IsKeyPressed(ImGuiKey_Space, false)))) {
    open = !open;
    storage->SetBool(id, open);
  }
  draw_header_marks(cursorX, symbol, open);
  return open;
}

} // namespace engine::editor

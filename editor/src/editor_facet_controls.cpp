// Implements Facet's shared controls (editor_facet_controls.h).

#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"

#include "editor_fonts.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "imgui_internal.h"

#include "engine/core/app_icon.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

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
  // A disabled region fades the buttons in it, as every control; one turned
  // off by itself has a fade of its own.
  ImVec4 inkColor = theme_color_vec4(ink);
  inkColor.w *= button.enabled ? ImGui::GetStyle().Alpha : 0.6F;
  draw_symbol(list, button.symbol,
              ImVec2(min.x + ((side - glyph) * 0.5F),
                     min.y + ((side - glyph) * 0.5F)),
              glyph, ImGui::ColorConvertFloat4ToU32(inkColor));
  if ((button.tooltip != nullptr) && (button.tooltip[0] != '\0')) {
    show_item_tooltip("%s", button.tooltip);
  }
  return clicked && button.enabled;
}

void push_title_font(float scale) noexcept {
  ImGui::PushFont(editor_title_font(), ImGui::GetStyle().FontSizeBase * scale);
}

void pop_title_font() noexcept { ImGui::PopFont(); }

namespace {

constexpr ImU32 opaque_rgb(std::uint32_t rgb) noexcept {
  return IM_COL32((rgb >> 16U) & 0xFFU, (rgb >> 8U) & 0xFFU, rgb & 0xFFU, 255);
}

ImU32 white_at(float opacity) noexcept {
  return ImGui::ColorConvertFloat4ToU32(ImVec4(1.0F, 1.0F, 1.0F, opacity));
}

/// The icon's tile: a rounded square shaded along its gradient.
void draw_icon_tile(ImDrawList *list, ImVec2 min, float side) noexcept {
  const int first = list->VtxBuffer.Size;
  list->AddRectFilled(min, ImVec2(min.x + side, min.y + side), IM_COL32_WHITE,
                      side * core::app_icon::kCornerRadius);
  // ImGui mixes from one point to another by how far along the line between
  // them a vertex is; the line whose length is the inverse of the
  // gradient's makes that the icon's own x and y weights.
  constexpr float kLengthSquared =
      (core::app_icon::kGradientX * core::app_icon::kGradientX) +
      (core::app_icon::kGradientY * core::app_icon::kGradientY);
  const ImVec2 end(
      min.x + ((side * core::app_icon::kGradientX) / kLengthSquared),
      min.y + ((side * core::app_icon::kGradientY) / kLengthSquared));
  ImGui::ShadeVertsLinearColorGradientKeepAlpha(
      list, first, list->VtxBuffer.Size, min, end,
      opaque_rgb(core::app_icon::kTileLight),
      opaque_rgb(core::app_icon::kTileDark));
}

} // namespace

float draw_cut_text(const char *text, const char *end, ImVec2 at, float right,
                    const ImVec4 &color) noexcept {
  // Without an end ImGui stops at "##", as in a label.
  const char *const last = (end != nullptr) ? end : text + std::strlen(text);
  const ImVec2 size = ImGui::CalcTextSize(text, last);
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at,
                            ImVec2(right, at.y + size.y), right, text, last,
                            &size);
  ImGui::PopStyleColor();
  return std::min(at.x + size.x, right);
}

void quiet_note(const char *text, ThemeTone tone) noexcept {
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(tone));
  ImGui::TextWrapped("%s", text);
  ImGui::PopStyleColor();
}

bool chip(const char *text, bool first, bool removable) noexcept {
  const float height = ImGui::GetFrameHeight();
  const float line = ImGui::GetFontSize();
  const float pad = ImGui::GetStyle().FramePadding.x;
  const float cross = removable ? std::round(line * 0.75F) : 0.0F;
  const float tail = removable ? (cross + editor_px(4.0F)) : 0.0F;
  const float room = ImGui::GetContentRegionAvail().x;
  const float width =
      std::min(ImGui::CalcTextSize(text).x + (pad * 2.0F) + tail, room);
  const float gap = editor_px(4.0F);
  const float right = ImGui::GetCursorScreenPos().x + room;
  if (!first && ((ImGui::GetItemRectMax().x + gap + width) <= right)) {
    ImGui::SameLine(0.0F, gap);
  }
  const ImVec2 min = ImGui::GetCursorScreenPos();
  ImGui::PushID(text);
  const bool clicked =
      ImGui::InvisibleButton("##chip", ImVec2(width, height)) && removable;
  ImGui::PopID();
  const bool lit = removable && ImGui::IsItemHovered();
  const ThemeTokens &t = current_theme_tokens();
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ImVec2 max(min.x + width, min.y + height);
  const float rounding = ImGui::GetStyle().FrameRounding;
  list->AddRectFilled(min, max, theme_color_u32(t.track), rounding);
  if (lit) {
    list->AddRect(min, max, theme_color_u32(t.textTertiary), rounding, 0,
                  std::max(1.0F, editor_px(1.0F)));
  }
  static_cast<void>(draw_cut_text(
      text, nullptr, ImVec2(min.x + pad, min.y + ((height - line) * 0.5F)),
      max.x - tail - editor_px(2.0F), theme_color_vec4(t.text)));
  if (removable) {
    draw_symbol(list, Symbol::Close,
                ImVec2(max.x - pad - cross + editor_px(2.0F),
                       min.y + ((height - cross) * 0.5F)),
                cross, theme_color_u32(lit ? t.text : t.icon));
  }
  return clicked;
}

void draw_app_icon(ImDrawList *list, ImVec2 at, float size) noexcept {
  // On whole pixels, so the strokes that cover whole pixels at this size do.
  const ImVec2 min(std::round(at.x), std::round(at.y));
  const float side = std::round(size);
  draw_icon_tile(list, min, side);
  // The whole letter at the faintest face's white, then each face brings
  // its own part up to its white.
  float base = 1.0F;
  for (const core::AppIconFacet &facet : core::kAppIconFacets) {
    base = std::min(base, facet.white);
  }
  ImVec2 points[std::size(core::kAppIconOutline)];
  const auto place = [&](const core::AppIconPoint *from, int count) noexcept {
    for (int i = 0; i < count; ++i) {
      points[i] =
          ImVec2(min.x + (from[i].x * side), min.y + (from[i].y * side));
    }
  };
  constexpr int kOutlineCount =
      static_cast<int>(std::size(core::kAppIconOutline));
  place(core::kAppIconOutline, kOutlineCount);
  list->AddConcavePolyFilled(points, kOutlineCount, white_at(base));
  for (const core::AppIconFacet &facet : core::kAppIconFacets) {
    place(facet.points, facet.pointCount);
    list->AddConvexPolyFilled(
        points, facet.pointCount,
        white_at(1.0F - ((1.0F - facet.white) / (1.0F - base))));
  }
}

bool primary_button(const char *label, ImVec2 size) noexcept {
  const AccentColors a = current_accent_colors();
  ImVec4 hovered = theme_color_vec4(a.base);
  hovered.w *= 0.86F;
  ImGui::PushStyleColor(ImGuiCol_Button, theme_color_vec4(a.base));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hovered);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme_color_vec4(a.base));
  ImGui::PushStyleColor(ImGuiCol_Text, theme_color_vec4(a.onBase));
  const bool clicked = ImGui::Button(label, size);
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

float toolbar_rule_width() noexcept { return editor_px(9.0F); }

void toolbar_rule() noexcept {
  const float height = ImGui::GetFrameHeight();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float width = toolbar_rule_width();
  ImGui::Dummy(ImVec2(width, height));
  const float x = at.x + (width * 0.5F);
  ImGui::GetWindowDrawList()->AddLine(
      ImVec2(x, at.y + (height * 0.25F)), ImVec2(x, at.y + (height * 0.75F)),
      theme_color_u32(current_theme_tokens().hairlineStrong), editor_px(1.0F));
}

namespace {

/// The room between a segment's label and its count.
float count_gap() noexcept { return editor_px(5.0F); }

/// The side of the symbol a segment draws in its label's place.
float segment_glyph() noexcept { return editor_px(15.0F); }

/// Draws what a segment `height` pixels tall names itself by at `at`, its
/// left end on the text's line: `symbol`, or without one `label`. Returns
/// the width drawn.
float draw_segment_face(ImVec2 at, float height, const char *label,
                        Symbol symbol, ImU32 ink) noexcept {
  const char *labelEnd = ImGui::FindRenderedTextEnd(label);
  ImGui::LogText(" %.*s", static_cast<int>(labelEnd - label), label);
  if (symbol == Symbol::Count) {
    ImGui::GetWindowDrawList()->AddText(at, ink, label, labelEnd);
    return ImGui::CalcTextSize(label, labelEnd).x;
  }
  const float glyph = segment_glyph();
  const float top = at.y - ImGui::GetStyle().FramePadding.y;
  draw_symbol(ImGui::GetWindowDrawList(), symbol,
              ImVec2(at.x, top + ((height - glyph) * 0.5F)), glyph, ink);
  show_item_tooltip("%.*s", static_cast<int>(labelEnd - label), label);
  return glyph;
}

} // namespace

bool segment_toggle(const char *label, bool *on, const char *count,
                    Symbol symbol) noexcept {
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const ImVec2 size(segment_width(label, count, symbol),
                    ImGui::GetFrameHeight());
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
  const ImVec2 face(min.x + style.FramePadding.x, min.y + style.FramePadding.y);
  const float drawn =
      draw_segment_face(face, size.y, label, symbol,
                        theme_color_u32(*on ? a.text : t.textSecondary));
  if ((count != nullptr) && (count[0] != '\0')) {
    list->AddText(ImVec2(face.x + drawn + count_gap(), face.y),
                  theme_color_u32(t.textTertiary), count);
    ImGui::LogText(" %s", count);
  }
  return clicked;
}

float segment_width(const char *label, const char *count,
                    Symbol symbol) noexcept {
  float width =
      ((symbol == Symbol::Count) ? ImGui::CalcTextSize(label, nullptr, true).x
                                 : segment_glyph()) +
      (ImGui::GetStyle().FramePadding.x * 2.0F);
  if ((count != nullptr) && (count[0] != '\0')) {
    width += count_gap() + ImGui::CalcTextSize(count).x;
  }
  return width;
}

namespace {

/// The button at the right end of a search field, the last item, that
/// empties its `text`; true on the click that does.
bool draw_search_clear(const char *id, char *text) noexcept {
  const ImVec2 max = ImGui::GetItemRectMax();
  const float side = max.y - ImGui::GetItemRectMin().y;
  const ImVec2 min(max.x - side, max.y - side);
  ImGui::SetCursorScreenPos(min);
  ImGui::PushID(id);
  const bool clicked = ImGui::InvisibleButton("##clear", ImVec2(side, side));
  ImGui::PopID();
  const ThemeTokens &tokens = current_theme_tokens();
  const float glyph = editor_px(12.0F);
  const float inset = (side - glyph) * 0.5F;
  draw_symbol(ImGui::GetWindowDrawList(), Symbol::Close,
              ImVec2(min.x + inset, min.y + inset), glyph,
              theme_color_u32(ImGui::IsItemHovered() ? tokens.text
                                                     : tokens.textTertiary));
  show_item_tooltip("Clear");
  if (clicked) {
    text[0] = '\0';
  }
  return clicked;
}

} // namespace

bool search_field(const char *id, const char *hint, char *text,
                  std::size_t capacity, float width,
                  const char *tooltip) noexcept {
  const ImGuiStyle &style = ImGui::GetStyle();
  const float glyph = editor_px(14.0F);
  const ImVec2 min = ImGui::GetCursorScreenPos();
  // One item to the row it is on, whatever is drawn over the field.
  ImGui::BeginGroup();
  // ImGui pads a field's text the same on both sides, so the room the
  // symbol takes on the left is the button's on the right.
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x + glyph + editor_px(4.0F),
                             style.FramePadding.y));
  ImGui::SetNextItemWidth(width);
  ImGui::SetNextItemAllowOverlap();
  bool changed = ImGui::InputTextWithHint(id, hint, text, capacity,
                                          ImGuiInputTextFlags_EscapeClearsAll);
  ImGui::PopStyleVar();
  if ((tooltip != nullptr) && !ImGui::IsItemActive()) {
    show_item_tooltip("%s", tooltip);
  }
  const float height = ImGui::GetItemRectSize().y;
  draw_symbol(ImGui::GetWindowDrawList(), Symbol::Search,
              ImVec2(min.x + style.FramePadding.x,
                     min.y + ((height - glyph) * 0.5F)),
              glyph, theme_color_u32(current_theme_tokens().textTertiary));
  if (text[0] != '\0') {
    changed = draw_search_clear(id, text) || changed;
  }
  ImGui::EndGroup();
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

namespace {

/// Fills the row just drawn, the last item, across the window's width and
/// inset from its edges, under what is drawn on it.
void fill_row(ThemeColor fill) noexcept {
  const ImVec2 rowMin = ImGui::GetItemRectMin();
  const ImVec2 rowMax = ImGui::GetItemRectMax();
  const ImRect work = ImGui::GetCurrentWindow()->WorkRect;
  const float inset = editor_px(2.0F);
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->ChannelsSetCurrent(0);
  list->AddRectFilled(ImVec2(work.Min.x + inset, rowMin.y),
                      ImVec2(work.Max.x - inset, rowMax.y),
                      theme_color_u32(fill), ImGui::GetStyle().FrameRounding);
  list->ChannelsSetCurrent(1);
}

} // namespace

void row_pill(bool selected) noexcept {
  if (selected) {
    fill_row(current_accent_colors().base);
  } else if (ImGui::IsItemHovered()) {
    fill_row(current_theme_tokens().hover);
  }
}

ImU32 row_ink(bool selected, ThemeColor rest) noexcept {
  return theme_color_u32(selected ? current_accent_colors().onBase : rest);
}

void draw_row_chevron(ImVec2 at, float height, bool open, ImU32 ink) noexcept {
  const float slot = ImGui::GetFontSize();
  const float side = slot * 0.75F;
  draw_symbol(
      ImGui::GetWindowDrawList(),
      open ? Symbol::ChevronDown : Symbol::ChevronRight,
      ImVec2(at.x + ImGui::GetStyle().FramePadding.x + ((slot - side) * 0.5F),
             at.y + ((height - side) * 0.5F)),
      side, ink);
}

void end_rows() noexcept {
  ImGui::PopStyleColor(3);
  ImGui::GetWindowDrawList()->ChannelsMerge();
}

bool nav_row(Symbol symbol, const char *label, bool selected,
             const char *trailing) noexcept {
  // The symbol and the trailing count sit as far inside the pill as the
  // pill sits inside the list, measured from the pill's own edges, which
  // fill_row draws two pixels inside the work area; the Selectable's rect
  // reaches half an item spacing past it on each side.
  const ImRect work = ImGui::GetCurrentWindow()->WorkRect;
  const float pillLeft = work.Min.x + editor_px(2.0F);
  const float pillRight = work.Max.x - editor_px(2.0F);
  const float inset = editor_px(8.0F);
  const float glyph = ImGui::GetFontSize();
  const float labelX = (pillLeft + inset + glyph + editor_px(8.0F)) -
                       ImGui::GetCursorScreenPos().x;
  char id[128] = {};
  std::snprintf(id, sizeof(id), "%*s%s###page_%s", label_pad_spaces(labelX), "",
                label, label);
  // A row taller than its text keeps the text on its middle line.
  ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0F, 0.5F));
  const bool clicked =
      ImGui::Selectable(id, selected, ImGuiSelectableFlags_None,
                        ImVec2(0.0F, ImGui::GetFrameHeight()));
  ImGui::PopStyleVar();
  const ThemeTokens &tokens = current_theme_tokens();
  const AccentColors accent = current_accent_colors();
  if (selected) {
    fill_row(accent.soft);
  } else if (ImGui::IsItemHovered()) {
    fill_row(tokens.hover);
  }
  const float top = ImGui::GetItemRectMin().y;
  const float height = ImGui::GetItemRectSize().y;
  ImDrawList *list = ImGui::GetWindowDrawList();
  draw_symbol(list, symbol,
              ImVec2(pillLeft + inset, top + ((height - glyph) * 0.5F)), glyph,
              theme_color_u32(selected ? accent.text : tokens.icon));
  if ((trailing != nullptr) && (trailing[0] != '\0')) {
    const ImVec2 size = ImGui::CalcTextSize(trailing);
    list->AddText(
        ImVec2(pillRight - inset - size.x, top + ((height - size.y) * 0.5F)),
        theme_color_u32(tokens.textTertiary), trailing);
  }
  return clicked;
}

namespace {

/// Draws a dashed line from `a` to `b`, `dash` on and `gap` off.
void dashed_line(ImDrawList *list, ImVec2 a, ImVec2 b, ImU32 color,
                 float dash, float gap) noexcept {
  const float dx = b.x - a.x;
  const float dy = b.y - a.y;
  const float length = std::sqrt((dx * dx) + (dy * dy));
  if (length <= 0.0F) {
    return;
  }
  const float ux = dx / length;
  const float uy = dy / length;
  for (float t = 0.0F; t < length; t += dash + gap) {
    const float end = std::min(t + dash, length);
    list->AddLine(ImVec2(a.x + (ux * t), a.y + (uy * t)),
                  ImVec2(a.x + (ux * end), a.y + (uy * end)), color,
                  editor_px(1.0F));
  }
}

/// A rounded rectangle outlined in dashes: dashed straight edges and
/// solid quarter arcs at the corners.
void dashed_rect(ImDrawList *list, ImVec2 min, ImVec2 max, ImU32 color,
                 float rounding) noexcept {
  const float dash = editor_px(4.0F);
  const float gap = editor_px(3.0F);
  dashed_line(list, ImVec2(min.x + rounding, min.y),
              ImVec2(max.x - rounding, min.y), color, dash, gap);
  dashed_line(list, ImVec2(min.x + rounding, max.y),
              ImVec2(max.x - rounding, max.y), color, dash, gap);
  dashed_line(list, ImVec2(min.x, min.y + rounding),
              ImVec2(min.x, max.y - rounding), color, dash, gap);
  dashed_line(list, ImVec2(max.x, min.y + rounding),
              ImVec2(max.x, max.y - rounding), color, dash, gap);
  constexpr float kQuarter = 1.5707964F;
  const ImVec2 centres[4] = {
      ImVec2(min.x + rounding, min.y + rounding),
      ImVec2(max.x - rounding, min.y + rounding),
      ImVec2(max.x - rounding, max.y - rounding),
      ImVec2(min.x + rounding, max.y - rounding)};
  for (int i = 0; i < 4; ++i) {
    const float start = kQuarter * static_cast<float>(i + 2);
    list->PathArcTo(centres[i], rounding, start, start + kQuarter);
    list->PathStroke(color, 0, editor_px(1.0F));
  }
}

} // namespace

bool dashed_button(const char *label) noexcept {
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = ImGui::GetFrameHeight() + editor_px(6.0F);
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton(label, ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered();
  const ThemeTokens &tokens = current_theme_tokens();
  ImDrawList *list = ImGui::GetWindowDrawList();
  const ImVec2 max(min.x + width, min.y + height);
  const float rounding = editor_px(8.0F);
  if (hovered) {
    list->AddRectFilled(min, max, theme_color_u32(tokens.hover), rounding);
  }
  dashed_rect(list, ImVec2(min.x + 0.5F, min.y + 0.5F),
              ImVec2(max.x - 0.5F, max.y - 0.5F),
              theme_color_u32(tokens.hairlineStrong), rounding);
  const char *end = ImGui::FindRenderedTextEnd(label);
  const ImVec2 text = ImGui::CalcTextSize(label, end);
  const float glyph = editor_px(14.0F);
  const float gap = editor_px(6.0F);
  const float startX = min.x + ((width - (glyph + gap + text.x)) * 0.5F);
  const ImU32 ink = theme_color_u32(hovered ? tokens.text : tokens.textSecondary);
  draw_symbol(list, Symbol::Plus,
              ImVec2(startX, min.y + ((height - glyph) * 0.5F)), glyph, ink);
  list->AddText(ImVec2(startX + glyph + gap, min.y + ((height - text.y) * 0.5F)),
                ink, label, end);
  ImGui::LogText("%.*s", static_cast<int>(end - label), label);
  return clicked;
}

namespace {

/// Draws `text` centred on the panel's width, wrapped a margin inside it,
/// in `ink`.
void centred_lines(const char *text, ThemeColor ink) noexcept {
  const float margin = editor_px(16.0F);
  const float left = ImGui::GetCursorPosX();
  const float width = ImGui::GetContentRegionAvail().x;
  const float room = std::max(1.0F, width - (margin * 2.0F));
  ImGui::PushStyleColor(ImGuiCol_Text, theme_color_vec4(ink));
  const char *end = text + std::strlen(text);
  for (const char *line = text; line < end;) {
    // At least one whole character, however narrow the panel.
    const char *next = ImGui::GetFont()->CalcWordWrapPosition(
        ImGui::GetFontSize(), line, end, room);
    ImGui::SetCursorPosX(
        left +
        std::max(margin, (width - ImGui::CalcTextSize(line, next).x) * 0.5F));
    ImGui::TextUnformatted(line, next);
    line = next;
    while ((line < end) && (*line == ' ')) {
      ++line;
    }
  }
  ImGui::PopStyleColor();
}

} // namespace

void empty_state(Symbol symbol, const char *title, const char *hint) noexcept {
  const ThemeTokens &t = current_theme_tokens();
  const ImVec2 room = ImGui::GetContentRegionAvail();
  const float glyph = editor_px(28.0F);
  const float text = ImGui::GetTextLineHeightWithSpacing() * 3.0F;
  // A third of the way down reads as the panel's middle.
  const float above = (room.y - glyph - text) * 0.33F;
  ImGui::Dummy(ImVec2(0.0F, std::clamp(above, 0.0F, editor_px(120.0F))));
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(room.x, glyph));
  draw_symbol(ImGui::GetWindowDrawList(), symbol,
              ImVec2(at.x + ((room.x - glyph) * 0.5F), at.y), glyph,
              theme_color_u32(t.textTertiary));
  centred_lines(title, t.textSecondary);
  if ((hint != nullptr) && (hint[0] != '\0')) {
    centred_lines(hint, t.textTertiary);
  }
}

namespace {

/// The glyph a section header's symbol is drawn at.
float header_glyph() noexcept { return editor_px(16.0F); }

/// The room between a header and what follows it, its own rows or the
/// header after it when it is closed.
float header_gap() noexcept { return std::round(editor_px(4.0F)); }

/// Where the window keeps the height the cursor had after the header drawn
/// last in it.
ImGuiID header_end_key() noexcept {
  return ImHashStr("##facet_header_end", 0U, ImGui::GetCurrentWindow()->ID);
}

/// Opens the room above a header that parts its section from the one
/// before: more than there is below it, so a header reads as its own
/// rows'. One at its window's top, or right under a closed one, needs none.
void part_section() noexcept {
  const ImGuiWindow *window = ImGui::GetCurrentWindow();
  const bool first =
      window->DC.CursorPos.y <= (window->DC.CursorStartPos.y + 1.0F);
  const float above =
      ImGui::GetStateStorage()->GetFloat(header_end_key(), -1.0F);
  if (!first && (ImGui::GetCursorPosY() != above)) {
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(editor_px(8.0F)));
  }
}

/// Sets the cursor where what follows the header just drawn starts. The
/// window's own cursor is moved, as ImGui wants an item after one set
/// through its call and a closed header may be the last thing drawn.
void end_header() noexcept {
  ImGui::GetCurrentWindow()->DC.CursorPos.y +=
      header_gap() - ImGui::GetStyle().ItemSpacing.y;
  ImGui::GetStateStorage()->SetFloat(header_end_key(), ImGui::GetCursorPosY());
}

/// Draws the chevron, symbol and label of the header just drawn, from the
/// cursor x it started at. The label is in the title face and cut where a
/// control laid over the row's end begins.
void draw_header_face(float cursorX, const char *label, Symbol symbol,
                      bool open) noexcept {
  const ThemeTokens &t = current_theme_tokens();
  const float top = ImGui::GetItemRectMin().y;
  const float height = ImGui::GetItemRectSize().y;
  const float right = ImGui::GetItemRectMax().x - height;
  draw_row_chevron(ImVec2(cursorX, top), height, open,
                   theme_color_u32(t.textTertiary));
  const float glyph = header_glyph();
  const float symbolX = cursorX + ImGui::GetTreeNodeToLabelSpacing();
  draw_symbol(ImGui::GetWindowDrawList(), symbol,
              ImVec2(symbolX, top + ((height - glyph) * 0.5F)), glyph,
              theme_color_u32(t.icon));
  push_title_font();
  static_cast<void>(
      draw_cut_text(label, ImGui::FindRenderedTextEnd(label),
                    ImVec2(symbolX + glyph + editor_px(6.0F),
                           top + ((height - ImGui::GetFontSize()) * 0.5F)),
                    right, ImGui::GetStyleColorVec4(ImGuiCol_Text)));
  pop_title_font();
}

} // namespace

bool section_header(const char *label, Symbol symbol,
                    bool defaultOpen) noexcept {
  part_section();
  ImGui::PushID(label);
  ImGuiStorage *storage = ImGui::GetStateStorage();
  const ImGuiID id = ImGui::GetID("##header");
  bool open = storage->GetBool(id, defaultOpen);

  const ThemeTokens &t = current_theme_tokens();
  ImGui::PushStyleColor(ImGuiCol_Header, theme_color_vec4(0x00000000U));
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, theme_color_vec4(t.hover));
  ImGui::PushStyleColor(ImGuiCol_HeaderActive,
                        theme_color_vec4(t.segmentOn));
  // A framed leaf with no label: ImGui draws the row, and opening is ours.
  // A label it drew would widen the panel's content by all of itself.
  // A caller may lay a control over the row's end, whose clicks are not the
  // row's: the flag a tree node has for that reaches only the node's own
  // press, not IsItemClicked, which opens the section here.
  const float cursorX = ImGui::GetCursorScreenPos().x;
  ImGui::SetNextItemAllowOverlap();
  // ImGui widens a framed node by half the window's padding at each side;
  // with none of it the row is as wide as the card under it.
  ImGuiWindow *window = ImGui::GetCurrentWindow();
  const float padding = std::exchange(window->WindowPadding.x, 0.0F);
  static_cast<void>(ImGui::TreeNodeEx(
      "##header", ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_Leaf |
                      ImGuiTreeNodeFlags_NoTreePushOnOpen |
                      ImGuiTreeNodeFlags_SpanAvailWidth));
  window->WindowPadding.x = padding;
  ImGui::PopStyleColor(3);
  if (ImGui::IsItemClicked(ImGuiMouseButton_Left) ||
      (ImGui::IsItemFocused() &&
       (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
        ImGui::IsKeyPressed(ImGuiKey_Space, false)))) {
    open = !open;
    storage->SetBool(id, open);
  }
  draw_header_face(cursorX, label, symbol, open);
  end_header();
  ImGui::PopID();
  return open;
}

} // namespace engine::editor

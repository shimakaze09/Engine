// Implements Facet's shared controls (editor_facet_controls.h).

#include "editor_facet_controls.h"

#include "editor_fonts.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "imgui_internal.h"

#include "engine/core/app_icon.h"
#include "engine/core/string_util.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <iterator>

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

namespace {

/// The room between a segment's label and its count.
float count_gap() noexcept { return editor_px(5.0F); }

} // namespace

bool segment_toggle(const char *label, bool *on, const char *count) noexcept {
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const ImVec2 size(segment_width(label, count), ImGui::GetFrameHeight());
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
  const char *labelEnd = ImGui::FindRenderedTextEnd(label);
  list->AddText(
      ImVec2(min.x + style.FramePadding.x, min.y + style.FramePadding.y),
      theme_color_u32(*on ? a.text : t.textSecondary), label, labelEnd);
  ImGui::LogText(" %.*s", static_cast<int>(labelEnd - label), label);
  if ((count != nullptr) && (count[0] != '\0')) {
    list->AddText(ImVec2(min.x + style.FramePadding.x +
                             ImGui::CalcTextSize(label, labelEnd).x +
                             count_gap(),
                         min.y + style.FramePadding.y),
                  theme_color_u32(t.textTertiary), count);
    ImGui::LogText(" %s", count);
  }
  return clicked;
}

float segment_width(const char *label, const char *count) noexcept {
  float width = ImGui::CalcTextSize(label, nullptr, true).x +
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
  ImGui::SetItemTooltip("Clear");
  if (clicked) {
    text[0] = '\0';
  }
  return clicked;
}

} // namespace

bool search_field(const char *id, const char *hint, char *text,
                  std::size_t capacity, float width) noexcept {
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

/// The card being drawn: where it starts, the right edge it ends at, what
/// its rows' right edge was before it narrowed them, and how many property
/// rows it holds so far. Main thread only, like ImGui.
struct CardState final {
  int depth = 0;
  CardRows spread = CardRows::Close;
  ImVec2 min{};
  float maxX = 0.0F;
  float savedWorkMaxX = 0.0F;
  float savedContentMaxX = 0.0F;
  int rows = 0;
};
CardState g_card{};

/// Its own splitter, as the Entities and Assets rows use the draw list's,
/// so a card around such a list never nests one split inside the other.
ImDrawListSplitter g_cardSplitter{};

float card_inset() noexcept { return editor_px(10.0F); }

/// The room above a card's first row and below its last, past the item
/// spacing each of those has already.
float card_padding() noexcept {
  return editor_px((g_card.spread == CardRows::Apart) ? 6.0F : 2.0F);
}

/// A hairline above every property row of a card but its first, midway
/// between the two.
void separate_card_row() noexcept {
  if ((g_card.depth != 1) || (g_card.rows++ == 0)) {
    return;
  }
  // Rows spread apart have an empty line of their own between them, with
  // the item spacing on either side of it.
  const float line =
      (g_card.spread == CardRows::Apart) ? editor_px(4.0F) : 0.0F;
  float room = ImGui::GetStyle().ItemSpacing.y;
  if (line > 0.0F) {
    ImGui::Dummy(ImVec2(0.0F, line));
    room = (room * 2.0F) + line;
  }
  const float middle = room * 0.5F;
  const float y = std::round(ImGui::GetCursorScreenPos().y - middle);
  ImGui::GetWindowDrawList()->AddLine(
      ImVec2(g_card.min.x + card_inset(), y), ImVec2(g_card.maxX, y),
      theme_color_u32(current_theme_tokens().hairline));
}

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

void begin_card(CardRows rows) noexcept {
  if (g_card.depth++ > 0) {
    return;
  }
  g_card.spread = rows;
  ImGuiWindow *window = ImGui::GetCurrentWindow();
  g_card.min = ImGui::GetCursorScreenPos();
  g_card.maxX = g_card.min.x + ImGui::GetContentRegionAvail().x;
  g_card.savedWorkMaxX = window->WorkRect.Max.x;
  g_card.savedContentMaxX = window->ContentRegionRect.Max.x;
  g_card.rows = 0;
  g_cardSplitter.Split(window->DrawList, 2);
  g_cardSplitter.SetCurrentChannel(window->DrawList, 1);
  ImGui::Dummy(ImVec2(0.0F, card_padding()));
  ImGui::Indent(card_inset());
  // The rows' own right edge, so a row's value ends inside the card.
  window->WorkRect.Max.x = g_card.maxX - card_inset();
  window->ContentRegionRect.Max.x = g_card.maxX - card_inset();
}

void end_card() noexcept {
  if ((g_card.depth == 0) || (--g_card.depth > 0)) {
    return;
  }
  ImGuiWindow *window = ImGui::GetCurrentWindow();
  ImGui::Unindent(card_inset());
  window->WorkRect.Max.x = g_card.savedWorkMaxX;
  window->ContentRegionRect.Max.x = g_card.savedContentMaxX;
  // The last row's item spacing, which the cursor is past, and the padding
  // make the same room here as above the first row.
  const float bottom = ImGui::GetCursorScreenPos().y + card_padding();
  ImGui::Dummy(ImVec2(0.0F, card_padding()));
  g_cardSplitter.SetCurrentChannel(window->DrawList, 0);
  const ThemeTokens &tokens = current_theme_tokens();
  const float rounding = editor_px(8.0F);
  const ImVec2 max(g_card.maxX, bottom);
  window->DrawList->AddRectFilled(g_card.min, max,
                                  theme_color_u32(tokens.raised), rounding);
  window->DrawList->AddRect(g_card.min, max, theme_color_u32(tokens.hairline),
                            rounding);
  g_cardSplitter.Merge(window->DrawList);
}

bool toggle_switch(const char *id, bool *on) noexcept {
  const float frame = ImGui::GetFrameHeight();
  const float height = std::round(frame * 0.72F);
  const float width = std::round(height * 1.75F);
  const float avail = ImGui::GetContentRegionAvail().x;
  if (avail > width) {
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - width);
  }
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(width, frame));
  if (clicked) {
    *on = !*on;
  }
  ImGui::LogText("%s", *on ? "[x]" : "[ ]");
  // The knob eases to its side over about a tenth of a second.
  ImGuiStorage *storage = ImGui::GetStateStorage();
  const ImGuiID key = ImGui::GetItemID();
  const float target = *on ? 1.0F : 0.0F;
  float t = storage->GetFloat(key, target);
  const float step = ImGui::GetIO().DeltaTime * 10.0F;
  t = (t < target) ? std::min(target, t + step) : std::max(target, t - step);
  storage->SetFloat(key, t);

  const ThemeTokens &tokens = current_theme_tokens();
  const ImVec2 min(at.x, at.y + std::round((frame - height) * 0.5F));
  const ImVec2 max(min.x + width, min.y + height);
  const ImU32 track = ImGui::IsItemHovered()
                          ? theme_color_u32(tokens.hairlineStrong)
                          : theme_color_u32(tokens.track);
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->AddRectFilled(min, max, track, height * 0.5F);
  if (t > 0.0F) {
    const ImU32 accent = theme_color_u32(current_accent_colors().base);
    list->AddRectFilled(min, max,
                        (accent & ~IM_COL32_A_MASK) |
                            (static_cast<ImU32>(255.0F * t)
                             << IM_COL32_A_SHIFT),
                        height * 0.5F);
  }
  const float inset = editor_px(2.0F);
  const float radius = (height * 0.5F) - inset;
  const float x = min.x + inset + radius + (t * (width - (2.0F * (inset + radius))));
  list->AddCircleFilled(ImVec2(x, min.y + (height * 0.5F)), radius,
                        IM_COL32_WHITE);
  return clicked;
}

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

/// The widest property label `window` drew last frame that fitted beside
/// its value, after counting `labelWidth` into this frame's when it is no
/// wider than `limit`: the column every row of the window lines its value
/// up behind, as Unity's Inspector lines up every component's values
/// behind one label width. A label past the limit sits above its value
/// and leaves the column to the rest.
float shared_label_column(ImGuiWindow *window, float labelWidth,
                          float limit) noexcept {
  ImGuiStorage &storage = window->StateStorage;
  const ImGuiID frameKey = ImHashStr("##facet_label_frame", 0U, window->ID);
  const ImGuiID widestKey = ImHashStr("##facet_label_widest", 0U, window->ID);
  const ImGuiID columnKey = ImHashStr("##facet_label_column", 0U, window->ID);
  const int frame = ImGui::GetFrameCount();
  if (storage.GetInt(frameKey, -1) != frame) {
    storage.SetInt(frameKey, frame);
    storage.SetFloat(columnKey, storage.GetFloat(widestKey, 0.0F));
    storage.SetFloat(widestKey, 0.0F);
  }
  if (labelWidth <= limit) {
    storage.SetFloat(widestKey,
                     std::max(storage.GetFloat(widestKey, 0.0F), labelWidth));
  }
  return storage.GetFloat(columnKey, 0.0F);
}

} // namespace

void begin_property(const char *label, float minValueWidth) noexcept {
  ImGui::PushID(label);
  const char *end = ImGui::FindRenderedTextEnd(label);
  if (end == label) {
    return;
  }
  separate_card_row();
  const ImGuiStyle &style = ImGui::GetStyle();
  const float available = ImGui::GetContentRegionAvail().x;
  const ImVec2 size = ImGui::CalcTextSize(label, end);
  const float labelWidth = size.x + style.ItemSpacing.x;
  // Unity's Inspector gives its labels about two fifths of the row; here
  // the column widens to the window's widest label, up to half the row,
  // so no label is cut short, and a label that will not fit beside its
  // value sits above it instead, as a narrow panel's vectors do.
  const float preferred =
      std::clamp(available * 0.4F, editor_px(84.0F), editor_px(160.0F));
  const float limit = std::max(preferred, available * 0.5F);
  const float shared =
      shared_label_column(ImGui::GetCurrentWindow(), labelWidth, limit);
  const float twoColumn = std::max(preferred, std::min(shared, limit));
  const bool stacked = (labelWidth > twoColumn) ||
                       ((available - twoColumn) < minValueWidth);
  const float column = stacked ? available : twoColumn;
  const float height = ImGui::GetFrameHeight();
  const ImVec2 min = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(column, height));
  const bool hovered = ImGui::IsItemHovered();
  const float textMax = min.x + column - style.ItemSpacing.x;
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

float combo_chevron_room() noexcept {
  return (ImGui::GetFontSize() * 0.75F) +
         (ImGui::GetStyle().FramePadding.x * 2.0F);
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
  const float glyph = ImGui::GetFontSize() * 0.75F;
  const float pad = ImGui::GetStyle().FramePadding.x;
  const float chevron = max.x - pad - glyph;
  draw_symbol(list, Symbol::ChevronDown,
              ImVec2(chevron, min.y + ((max.y - min.y - glyph) * 0.5F)), glyph,
              ImGui::GetColorU32(theme_color_u32(current_theme_tokens().icon)));
  if (preview != nullptr) {
    const float textMax = chevron - editor_px(4.0F);
    ImGui::RenderTextEllipsis(
        list, ImVec2(min.x + pad, min.y + ImGui::GetStyle().FramePadding.y),
        ImVec2(textMax, max.y), textMax, preview, nullptr, nullptr);
  }
  return open;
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
    const bool chosen = i == *index;
    if (ImGui::Selectable(names[i], chosen) && !chosen) {
      *index = i;
      changed = true;
    }
    if (chosen && ImGui::IsWindowAppearing()) {
      ImGui::SetItemDefaultFocus();
    }
    ImGui::PopID();
  }
  ImGui::EndCombo();
  return changed;
}

namespace {

/// The run of spaces a menu row passes ImGui as its icon, so ImGui keeps a
/// symbol column as wide as a symbol in every row of the menu.
const char *menu_gutter() noexcept {
  static char gutter[72] = {};
  const int spaces = label_pad_spaces(ImGui::GetFontSize());
  std::memset(gutter, ' ', static_cast<std::size_t>(spaces));
  gutter[spaces] = '\0';
  return gutter;
}

/// Draws `symbol` on `list` in the symbol column of the menu row that
/// started at `row`, on the line its label is written on.
void draw_menu_symbol(ImDrawList *list, Symbol symbol, ImVec2 row,
                      float iconOffset, bool enabled) noexcept {
  const float glyph = ImGui::GetFontSize() * 0.9F;
  const ThemeTokens &t = current_theme_tokens();
  draw_symbol(list, symbol,
              ImVec2(row.x + iconOffset,
                     row.y + ((ImGui::GetFontSize() - glyph) * 0.5F)),
              glyph, theme_color_u32(enabled ? t.icon : t.textTertiary));
}

} // namespace

bool menu_item(Symbol symbol, const char *label, const char *shortcut,
               bool checked, bool enabled) noexcept {
  ImGuiWindow *window = ImGui::GetCurrentWindow();
  const ImVec2 row = window->DC.CursorPos;
  const float iconOffset = static_cast<float>(window->DC.MenuColumns.OffsetIcon);
  const bool clicked =
      ImGui::MenuItemEx(label, menu_gutter(), shortcut, checked, enabled);
  draw_menu_symbol(window->DrawList, symbol, row, iconOffset, enabled);
  return clicked;
}

bool begin_menu(Symbol symbol, const char *label, bool enabled) noexcept {
  // Measured, and drawn on the parent's list, before an open submenu
  // makes its own window current.
  ImGuiWindow *window = ImGui::GetCurrentWindow();
  const ImVec2 row = window->DC.CursorPos;
  const float iconOffset = static_cast<float>(window->DC.MenuColumns.OffsetIcon);
  ImDrawList *list = window->DrawList;
  const bool open = ImGui::BeginMenuEx(label, menu_gutter(), enabled);
  draw_menu_symbol(list, symbol, row, iconOffset, enabled);
  return open;
}

} // namespace engine::editor

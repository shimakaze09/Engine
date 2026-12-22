// Implements Facet's settings rows (editor_facet_properties.h).

#include "editor_facet_properties.h"

#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "imgui.h"
#include "imgui_internal.h"

#include "engine/core/string_util.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace engine::editor {

namespace {

/// The card being drawn: where it starts, the right edge it ends at, what
/// its rows' right edge was before it narrowed them, and where its last
/// property row left the cursor. Main thread only, like ImGui.
struct CardState final {
  int depth = 0;
  /// How many property rows are open, on a card or not: a slider's box is a
  /// row inside its slider's.
  int openRows = 0;
  CardRows spread = CardRows::Close;
  ImVec2 min{};
  float maxX = 0.0F;
  float savedWorkMaxX = 0.0F;
  float savedContentMaxX = 0.0F;
  float rowEndY = 0.0F;
  /// Whether that row had its value under its label.
  bool rowStacked = false;
};
CardState g_card{};

/// Its own splitter, as the Entities and Assets rows use the draw list's,
/// so a card around such a list never nests one split inside the other.
ImDrawListSplitter g_cardSplitter{};

float card_inset() noexcept { return editor_px(10.0F); }

/// The widest row whose fields fill it: a panel's. In a wider one, a
/// settings page's, a field is as wide as what it holds.
constexpr float kPanelRow = 420.0F;

/// The room above a card's first row and below its last, past the item
/// spacing each of those has already.
float card_padding() noexcept {
  return editor_px((g_card.spread == CardRows::Apart) ? 6.0F : 2.0F);
}

/// The room between two property rows of a card. A panel's stand close, as
/// they are read down a column; a row whose value is under its label needs
/// more, or its value would stand as near the next label as its own.
float card_row_gap(bool stacked) noexcept {
  if (g_card.spread == CardRows::Apart) {
    return editor_px(8.0F);
  }
  return editor_px(stacked ? 8.0F : 3.0F);
}

/// Puts the cursor where a card's next property row starts, which is
/// closer than the item spacing the row above it left.
void place_card_row(bool stacked) noexcept {
  if ((g_card.depth != 1) ||
      (ImGui::GetCursorScreenPos().y != g_card.rowEndY)) {
    return;
  }
  const float gap = card_row_gap(stacked || g_card.rowStacked);
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() -
                       ImGui::GetStyle().ItemSpacing.y + gap);
}

/// Notes where a property row of a card ended, for the row after it.
void finish_card_row() noexcept {
  g_card.rowEndY = ImGui::GetCursorScreenPos().y;
}

/// The switch's pill.
ImVec2 switch_size() noexcept {
  const float height = std::round(ImGui::GetFrameHeight() * 0.72F);
  return ImVec2(std::round(height * 1.75F), height);
}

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

/// The least room a value is drawn in, unscaled: a drop-down shows a word in
/// it and a slider still has a track.
constexpr float kLeastValue = 88.0F;

/// How wide the column of labels is in a row `available` pixels wide whose
/// own label takes `labelWidth`. Unity's Inspector gives its labels about
/// two fifths of the row; here the column widens to the window's widest
/// label, up to half the row, so no label is cut short.
float label_column(float available, float labelWidth) noexcept {
  const float preferred =
      std::clamp(available * 0.4F, editor_px(84.0F), editor_px(160.0F));
  const float limit = std::max(preferred, available * 0.5F);
  const float shared =
      shared_label_column(ImGui::GetCurrentWindow(), labelWidth, limit);
  return std::max(preferred, std::min(shared, limit));
}

/// Where the window keeps whether the pointer rests on the label of the
/// property row drawn last, and whether it was right-clicked this frame.
ImGuiID label_hovered_key() noexcept {
  return ImHashStr("##facet_label_hovered", 0U, ImGui::GetCurrentWindow()->ID);
}
ImGuiID label_menu_key() noexcept {
  return ImHashStr("##facet_label_menu", 0U, ImGui::GetCurrentWindow()->ID);
}

/// Notes for what follows a row what the pointer does on its label; nothing
/// for a row without one.
void note_label(bool rested, bool rightClicked) noexcept {
  ImGuiStorage *const storage = ImGui::GetStateStorage();
  storage->SetBool(label_hovered_key(), rested);
  storage->SetBool(label_menu_key(), rightClicked);
}

/// How wide the row the cursor is on is, from the window's indent to its
/// right edge.
float row_width() noexcept {
  const ImGuiWindow *window = ImGui::GetCurrentWindow();
  const float start =
      window->Pos.x + window->DC.Indent.x + window->DC.ColumnsOffset.x;
  return ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x -
         start;
}

/// Draws a row's label from `label` to `end` at the cursor, in a column
/// `column` pixels wide on a line `height` tall, cut with "..." where it
/// does not fit and then shown whole on hover.
void draw_property_label(const char *label, const char *end, float column,
                         float height) noexcept {
  const ImVec2 min = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(column, height));
  const bool rested = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
  // On the release, as ImGui opens an item's menu.
  note_label(rested, ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
                         ImGui::IsItemHovered(
                             ImGuiHoveredFlags_AllowWhenBlockedByPopup));
  const float textMax = min.x + column - ImGui::GetStyle().ItemSpacing.x;
  const float textY = min.y + ((height - ImGui::GetFontSize()) * 0.5F);
  static_cast<void>(
      draw_cut_text(label, end, ImVec2(min.x, textY), textMax,
                    theme_color_vec4(current_theme_tokens().textSecondary)));
  if (rested && ((min.x + ImGui::CalcTextSize(label, end).x) > textMax)) {
    show_tooltip("%.*s", static_cast<int>(end - label), label);
  }
}

/// Draws a switch's pill and knob `t` of the way from off (0) to on (1):
/// off is an outline with the knob in its colour, on is the accent with a
/// white knob, so the two differ by more than a hue on every surface.
void draw_switch(ImVec2 min, float t, bool hovered) noexcept {
  const ThemeTokens &tokens = current_theme_tokens();
  const ImVec2 size = switch_size();
  const ImVec2 max(min.x + size.x, min.y + size.y);
  const float rounding = size.y * 0.5F;
  const ThemeColor edge = hovered ? tokens.textSecondary : tokens.textTertiary;
  ImDrawList *list = ImGui::GetWindowDrawList();
  list->AddRectFilled(min, max, theme_color_u32(tokens.track), rounding);
  list->AddRect(min, max, theme_color_u32(edge), rounding, 0, editor_px(1.0F));
  if (t > 0.0F) {
    ImVec4 on = theme_color_vec4(current_accent_colors().base);
    on.w *= t;
    list->AddRectFilled(min, max, ImGui::GetColorU32(on), rounding);
  }
  const float inset = editor_px(3.0F);
  const float radius = rounding - inset;
  const float travel = size.x - (2.0F * rounding);
  const ImVec4 knob =
      ImLerp(theme_color_vec4(edge), ImVec4(1.0F, 1.0F, 1.0F, 1.0F), t);
  list->AddCircleFilled(
      ImVec2(min.x + rounding + (t * travel), min.y + rounding), radius,
      ImGui::GetColorU32(knob));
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
  g_card.rowEndY = -FLT_MAX;
  g_card.rowStacked = false;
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

namespace {

/// A switch at the cursor, or at the end of the row the cursor is on.
bool switch_at_cursor(const char *id, bool *on, bool atRowEnd) noexcept {
  const float frame = ImGui::GetFrameHeight();
  const float height = switch_size().y;
  const float width = switch_size().x;
  const float avail = ImGui::GetContentRegionAvail().x;
  if (atRowEnd && (avail > width)) {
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
  draw_switch(ImVec2(at.x, at.y + std::round((frame - height) * 0.5F)), t,
              ImGui::IsItemHovered());
  return clicked;
}

} // namespace

bool toggle_switch(const char *id, bool *on) noexcept {
  return switch_at_cursor(id, on, true);
}

void begin_property(const char *label, float minValueWidth) noexcept {
  ImGui::PushID(label);
  const bool inner = g_card.openRows++ > 0;
  const char *end = ImGui::FindRenderedTextEnd(label);
  if (end == label) {
    // A part of a value leaves its row's label as it was found.
    if (!inner) {
      note_label(false, false);
    }
    return;
  }
  const float available = ImGui::GetContentRegionAvail().x;
  const float labelWidth =
      ImGui::CalcTextSize(label, end).x + ImGui::GetStyle().ItemSpacing.x;
  // A value that needs more room than its column has takes the end of the
  // label's: a vector beside its short label reads better than under it.
  const float column =
      std::min(label_column(available, labelWidth),
               available - std::max(minValueWidth, editor_px(kLeastValue)));
  const bool stacked = labelWidth > column;
  place_card_row(stacked);
  g_card.rowStacked = stacked;
  if (stacked) {
    draw_property_label(label, end, available, ImGui::GetTextLineHeight());
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + editor_px(12.0F),
                               ImGui::GetCursorPosY() -
                                   ImGui::GetStyle().ItemSpacing.y +
                                   editor_px(3.0F)));
  } else {
    draw_property_label(label, end, column, ImGui::GetFrameHeight());
    ImGui::SameLine(0.0F, 0.0F);
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
}

void begin_value_row(const char *id) noexcept {
  ImGui::PushID(id);
  ++g_card.openRows;
  place_card_row(false);
  g_card.rowStacked = false;
  note_label(false, false);
  const float available = ImGui::GetContentRegionAvail().x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + label_column(available, 0.0F));
  ImGui::SetNextItemWidth(-FLT_MIN);
}

void end_property() noexcept {
  --g_card.openRows;
  finish_card_row();
  ImGui::PopID();
}

bool value_button(const char *label) noexcept {
  const float start = ImGui::GetCursorPosX();
  begin_value_row(label);
  const float width = ImGui::CalcTextSize(label, nullptr, true).x +
                      (ImGui::GetStyle().FramePadding.x * 2.0F);
  const float lacking = width - ImGui::GetContentRegionAvail().x;
  if (lacking > 0.0F) {
    ImGui::SetCursorPosX(std::max(start, ImGui::GetCursorPosX() - lacking));
  }
  const bool pressed = ImGui::Button(label);
  end_property();
  return pressed;
}

void cap_value_width(float most) noexcept {
  if (row_width() > editor_px(kPanelRow)) {
    ImGui::SetNextItemWidth(std::min(ImGui::CalcItemWidth(), editor_px(most)));
  }
}

namespace {

/// Draws `text` to read as a row's value `width` pixels wide, in line with
/// the text inside the fields around it, cut with "..." where it does not
/// fit. Hovering it shows `whole`, or without one the cut text.
void draw_value_text(const char *text, const char *whole,
                     float width) noexcept {
  const float pad = ImGui::GetStyle().FramePadding.x;
  const float room = std::max(width, pad * 2.0F);
  const float height = ImGui::GetFrameHeight();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(room, height));
  const ImVec2 min(at.x + pad, at.y + ((height - ImGui::GetFontSize()) * 0.5F));
  const float right = at.x + room;
  static_cast<void>(draw_cut_text(text, nullptr, min, right,
                                  ImGui::GetStyleColorVec4(ImGuiCol_Text)));
  const bool cut = (min.x + ImGui::CalcTextSize(text).x) > right;
  if ((whole != nullptr) || cut) {
    show_item_tooltip("%s", (whole != nullptr) ? whole : text);
  }
}

/// The button at a row's end that removes what the row is about.
bool remove_button(const char *tooltip) noexcept {
  ImGui::SameLine(0.0F, 0.0F);
  SymbolButton remove{};
  remove.id = "##remove";
  remove.symbol = Symbol::Trash;
  remove.tooltip = tooltip;
  return symbol_button(remove);
}

} // namespace

void text_row(const char *label, const char *text, const char *whole) noexcept {
  begin_property(label);
  draw_value_text(text, whole, ImGui::CalcItemWidth());
  end_property();
}

bool kept_row(const char *name, const char *text,
              const char *tooltip) noexcept {
  begin_property(name);
  draw_value_text(text, nullptr,
                  ImGui::CalcItemWidth() - ImGui::GetFrameHeight());
  const bool removed = remove_button(tooltip);
  end_property();
  return removed;
}

void explain_row(const char *text, const char *why) noexcept {
  if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) &&
      !ImGui::GetStateStorage()->GetBool(label_hovered_key(), false)) {
    return;
  }
  for (const char *part : {text, why}) {
    if ((part != nullptr) && (part[0] != '\0')) {
      add_tooltip("%s", part);
    }
  }
}

bool begin_row_menu(const char *id) noexcept {
  if (ImGui::GetStateStorage()->GetBool(label_menu_key(), false)) {
    ImGui::OpenPopup(id);
  }
  return ImGui::BeginPopupContextItem(id);
}

namespace {

/// Leaves more room under what stands above a heading than between two
/// rows; none where the heading is the first in its card or its window.
void leave_heading_gap() noexcept {
  const bool first =
      (g_card.depth > 0)
          ? (g_card.rowEndY == -FLT_MAX)
          : (ImGui::GetCursorPosY() <= ImGui::GetCursorStartPos().y);
  if (!first) {
    ImGui::Dummy(ImVec2(0.0F, editor_px(4.0F)));
  }
}

} // namespace

void group_heading(const char *label) noexcept {
  leave_heading_gap();
  push_title_font();
  ImGui::TextUnformatted(label);
  pop_title_font();
  g_card.rowStacked = false;
  finish_card_row();
}

bool item_heading(const char *label, const char *tooltip) noexcept {
  ImGui::PushID(label);
  leave_heading_gap();
  const float height = ImGui::GetFrameHeight();
  const float room = std::max(1.0F, ImGui::GetContentRegionAvail().x - height);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(room, height));
  push_title_font();
  const float ends = at.x + ImGui::CalcTextSize(label).x;
  static_cast<void>(draw_cut_text(
      label, nullptr,
      ImVec2(at.x, at.y + ((height - ImGui::GetFontSize()) * 0.5F)),
      at.x + room, ImGui::GetStyleColorVec4(ImGuiCol_Text)));
  pop_title_font();
  if (ends > (at.x + room)) {
    show_item_tooltip("%s", label);
  }
  const bool removed = remove_button(tooltip);
  g_card.rowStacked = false;
  finish_card_row();
  ImGui::PopID();
  return removed;
}

bool switch_row(const char *label, bool *on) noexcept {
  ImGui::PushID(label);
  const char *end = ImGui::FindRenderedTextEnd(label);
  bool atRowEnd = true;
  if (end != label) {
    place_card_row(false);
    g_card.rowStacked = false;
    const float available = ImGui::GetContentRegionAvail().x;
    const float labelWidth =
        ImGui::CalcTextSize(label, end).x + ImGui::GetStyle().ItemSpacing.x;
    // The switch's label is measured into the column only where the switch
    // stands in it.
    const float beside = label_column(available, 0.0F);
    atRowEnd = available <= editor_px(kPanelRow);
    const float room = std::max(1.0F, available - switch_size().x);
    draw_property_label(label, end,
                        atRowEnd ? room
                                 : std::min(std::max(beside, labelWidth), room),
                        ImGui::GetFrameHeight());
    ImGui::SameLine(0.0F, 0.0F);
  }
  const bool changed = switch_at_cursor(kPropertyValueId, on, atRowEnd);
  finish_card_row();
  ImGui::PopID();
  return changed;
}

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

} // namespace engine::editor

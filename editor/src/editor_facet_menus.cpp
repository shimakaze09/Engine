// Implements Facet's menus (editor_facet_menus.h).

#include "editor_facet_menus.h"

#include "editor_facet_controls.h"
#include "editor_session.h"
#include "editor_theme.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>

namespace engine::editor {

namespace {

/// Draws one menu row through ImGui and puts a rounded highlight under it.
/// ImGui's own highlight is square, so its colours are cleared while the
/// row draws and the fill goes on a channel below what it drew. Rows never
/// nest: a submenu's are drawn after its own row is finished.
class RowPainter final {
public:
  RowPainter() noexcept : m_list(ImGui::GetWindowDrawList()) {
    m_list->ChannelsSplit(2);
    m_list->ChannelsSetCurrent(1);
    const ImVec4 clear = theme_color_vec4(0x00000000U);
    for (const ImGuiCol slot : kCleared) {
      ImGui::PushStyleColor(slot, clear);
    }
  }
  RowPainter(const RowPainter &) = delete;
  RowPainter &operator=(const RowPainter &) = delete;

  /// Fills the row, the last item, while `lit`, and joins the channels.
  /// The row's list is not the current window's once its menu opened.
  ~RowPainter() noexcept {
    ImGui::PopStyleColor(static_cast<int>(std::size(kCleared)));
    if (m_lit) {
      m_list->ChannelsSetCurrent(0);
      m_list->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                            theme_color_u32(m_fill),
                            ImGui::GetStyle().FrameRounding);
    }
    m_list->ChannelsMerge();
  }

  ImDrawList *list() const noexcept { return m_list; }

  void light(ThemeColor fill) noexcept {
    m_lit = true;
    m_fill = fill;
  }

private:
  static constexpr ImGuiCol kCleared[] = {
      ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive,
      ImGuiCol_NavCursor};
  ImDrawList *m_list;
  bool m_lit = false;
  ThemeColor m_fill = 0U;
};

/// Whether the pointer or the keyboard is on the row just drawn, the last
/// item. `enabled` is the row's: ImGui records a disabled row as hovered.
bool row_pointed_at(bool enabled) noexcept {
  const ImGuiContext &g = *GImGui;
  const ImGuiID id = g.LastItemData.ID;
  return enabled &&
         ((g.HoveredId == id) || ((g.NavId == id) && g.NavCursorVisible));
}

/// The run of spaces a menu row passes ImGui as its icon, so ImGui keeps a
/// symbol column as wide as a symbol in every row of the menu.
const char *menu_gutter() noexcept {
  static char gutter[72] = {};
  const int spaces = label_pad_spaces(ImGui::GetFontSize());
  std::memset(gutter, ' ', static_cast<std::size_t>(spaces));
  gutter[spaces] = '\0';
  return gutter;
}

/// Where a row's symbol goes: the row's start and its menu's symbol
/// column.
struct RowOrigin final {
  ImVec2 at{};
  float symbolColumn = 0.0F;
};

/// The origin of the row about to be drawn, before ImGui moves the cursor
/// past it.
RowOrigin next_row_origin() noexcept {
  const ImGuiWindowTempData &layout = ImGui::GetCurrentWindow()->DC;
  return {layout.CursorPos, static_cast<float>(layout.MenuColumns.OffsetIcon)};
}

/// Draws `symbol` in the row's symbol column, on the line its label is
/// written on; nothing for Symbol::Count.
void draw_menu_symbol(ImDrawList *list, Symbol symbol, const RowOrigin &row,
                      bool enabled) noexcept {
  const float glyph = ImGui::GetFontSize() * 0.9F;
  const ThemeTokens &t = current_theme_tokens();
  draw_symbol(list, symbol,
              ImVec2(row.at.x + row.symbolColumn,
                     row.at.y + ((ImGui::GetFontSize() - glyph) * 0.5F)),
              glyph, theme_color_u32(enabled ? t.icon : t.textTertiary));
}

/// The symbol column's filler for `symbol`; nullptr for Symbol::Count,
/// whose row asks for no column.
const char *gutter_for(Symbol symbol) noexcept {
  return (symbol == Symbol::Count) ? nullptr : menu_gutter();
}

} // namespace

float place_menu_by_item(float most) noexcept {
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  const ImGuiViewport *viewport = ImGui::GetMainViewport();
  const float margin = editor_px(8.0F);
  const float bottom = viewport->WorkPos.y + viewport->WorkSize.y;
  const float below = bottom - max.y - margin;
  const float above = min.y - viewport->WorkPos.y - margin;
  const float wanted = editor_px(most);
  const bool hangs = (below >= wanted) || (below >= above);
  ImGui::SetNextWindowPos(ImVec2(min.x, hangs ? max.y : min.y),
                          ImGuiCond_Always, ImVec2(0.0F, hangs ? 0.0F : 1.0F));
  return std::max(editor_px(120.0F), std::min(wanted, hangs ? below : above));
}

bool begin_bar_menu(const char *label) noexcept {
  if (ImGui::GetCurrentWindow()->SkipItems) {
    return false;
  }
  // ImGui's row reaches half an item spacing past the word above and
  // below, so the spacing sets how tall the highlight and its hit area are.
  const float pad = std::floor(
      std::max(0.0F, editor_px(28.0F) - ImGui::GetFontSize()) * 0.5F);
  RowPainter painter{};
  ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, pad * 2.0F);
  const bool open = ImGui::BeginMenuEx(label, nullptr, true);
  ImGui::PopStyleVar();
  // The bar is the canvas, on which the light theme's hover tone does not
  // show, so a word takes the control and segment tones instead.
  const ThemeTokens &t = current_theme_tokens();
  if (open) {
    painter.light(t.segmentOn);
  } else if (row_pointed_at(true)) {
    painter.light(t.control);
  }
  return open;
}

bool menu_item(Symbol symbol, const char *label, const char *shortcut,
               bool checked, bool enabled) noexcept {
  if (ImGui::GetCurrentWindow()->SkipItems) {
    return false;
  }
  const RowOrigin row = next_row_origin();
  RowPainter painter{};
  const bool clicked =
      ImGui::MenuItemEx(label, gutter_for(symbol), shortcut, checked, enabled);
  if (row_pointed_at(enabled)) {
    painter.light(current_theme_tokens().hover);
  }
  draw_menu_symbol(painter.list(), symbol, row, enabled);
  return clicked;
}

bool menu_item(const char *label, const char *shortcut, bool checked,
               bool enabled) noexcept {
  return menu_item(Symbol::Count, label, shortcut, checked, enabled);
}

bool check_item(Symbol symbol, const char *label, bool *on) noexcept {
  ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
  const bool clicked = menu_item(symbol, label, nullptr, *on);
  ImGui::PopItemFlag();
  if (clicked) {
    *on = !*on;
  }
  return clicked;
}

bool check_item(const char *label, bool *on) noexcept {
  return check_item(Symbol::Count, label, on);
}

bool begin_menu(Symbol symbol, const char *label, bool enabled) noexcept {
  if (ImGui::GetCurrentWindow()->SkipItems) {
    return false;
  }
  const RowOrigin row = next_row_origin();
  RowPainter painter{};
  const bool open = ImGui::BeginMenuEx(label, gutter_for(symbol), enabled);
  if (open || row_pointed_at(enabled)) {
    painter.light(current_theme_tokens().hover);
  }
  draw_menu_symbol(painter.list(), symbol, row, enabled);
  return open;
}

bool begin_menu(const char *label, bool enabled) noexcept {
  return begin_menu(Symbol::Count, label, enabled);
}

} // namespace engine::editor

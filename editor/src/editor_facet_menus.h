// Facet's menus: the words of the menu bar, a menu's rows with their symbol
// column, and the rows that open a submenu, under one rounded highlight.
// ImGui keeps the behaviour (ids, keyboard, opening on hover); these own the
// look, so every menu of the editor reads the same.

#pragma once

#include "editor_symbols.h"

namespace engine::editor {

/// Places the popup that comes next by the last item, the button that opens
/// it: hanging from it, or standing on it where the window has more room
/// above. Returns how tall it may be there to be whole on screen, `most`
/// unscaled pixels at the most, for the caller to size it by. Main thread,
/// inside a window.
float place_menu_by_item(float most) noexcept;

/// A word of the menu bar being built, as ImGui::BeginMenu: true while its
/// menu is open; close that with ImGui::EndMenu. The highlight is a
/// control's height inside the taller bar. Main thread, inside a menu bar.
bool begin_bar_menu(const char *label) noexcept;

/// A menu row: `symbol` in the menu's symbol column before `label`, then
/// `shortcut` (nullptr for none) at the row's end and a check while
/// `checked`; otherwise ImGui::MenuItem, whose id `label` keeps. True on
/// the click that chooses it. Main thread, inside a menu or popup.
bool menu_item(Symbol symbol, const char *label, const char *shortcut = nullptr,
               bool checked = false, bool enabled = true) noexcept;

/// A menu row without a symbol. Beside rows that have one its label keeps
/// the symbol column's room, so labels line up.
bool menu_item(const char *label, const char *shortcut = nullptr,
               bool checked = false, bool enabled = true) noexcept;

/// A menu row that turns `*on` over, checked while it is on, and leaves its
/// menu open: for a menu whose rows are chosen several at a time. True on
/// the click. Main thread, inside a menu or popup.
bool check_item(Symbol symbol, const char *label, bool *on) noexcept;

/// A check row without a symbol.
bool check_item(const char *label, bool *on) noexcept;

/// A submenu's row with `symbol` in the menu's symbol column, as
/// ImGui::BeginMenu: true while the submenu is open; close it with
/// ImGui::EndMenu. Main thread, inside a menu or popup.
bool begin_menu(Symbol symbol, const char *label, bool enabled = true) noexcept;

/// A submenu's row without a symbol.
bool begin_menu(const char *label, bool enabled = true) noexcept;

} // namespace engine::editor

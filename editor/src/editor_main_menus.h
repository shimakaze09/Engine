// Declares the main menu bar's menus: File, Edit, Entity, Window and Help.
// Their rows come from the tables the rest of the editor reads: a command's
// from the action table (editor_shortcuts.h), a panel's from the panel table
// (editor_panel_windows.h), a creation's from the creations'
// (editor_entity_creations.h).

#pragma once

namespace engine::editor {

/// Draws the main menus into the menu bar being built, and the About dialog
/// their Help menu opens. Main thread, inside a menu bar.
void draw_main_menus() noexcept;

} // namespace engine::editor

// Declares the pages that edit the editor's own preferences (its theme and
// scale, the CJK font file, the Scene view, autosaves and shortcuts), shown
// in the Preferences window and by the project hub. What they set is kept
// by editor_preference_store.h.

#pragma once

namespace engine::editor {

/// Registers the preferences' console variables and the section that
/// stores them. Called with the ImGui context made and before the layout is
/// read, so a stored preference is applied before the fonts are built.
void register_editor_preferences() noexcept;

/// Draws the Preferences window while editor.show_preferences is set.
void draw_editor_preferences_panel() noexcept;

/// Draws the list of the preferences' pages and the page chosen over the
/// rest of the current window. Main thread, inside a window.
void draw_preferences_pages() noexcept;

/// Called while the pages are not shown: ends a shortcut capture begun on
/// them, so it takes no key meant elsewhere, and drops a font file typed
/// and not applied. Main thread.
void leave_preferences_pages() noexcept;

} // namespace engine::editor

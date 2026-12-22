// The editor's look at a UI scale: its fonts, Facet's geometry, the chosen
// theme's colours and the transform gizmo's pixel sizes. Built when the
// editor starts, and sized again between frames when the interface scale or
// the display the window is on changes.

#pragma once

namespace engine::editor {

/// The interface scales editor.ui_scale is held to: a half, below which
/// text at a display scale of 1 cannot be read, to three times.
inline constexpr float kMinInterfaceScale = 0.5F;
inline constexpr float kMaxInterfaceScale = 3.0F;

/// Registers the look's console variables: editor.ui_scale, how large the
/// interface is drawn relative to the display's own scale, and
/// editor.cjk_font, the file its Chinese and Japanese characters come from.
/// Called before the layout is read, since its stored lines set them.
void register_look_cvars() noexcept;

/// The interface scale in use, editor.ui_scale held to its range. 1 while
/// it is not registered.
float interface_scale() noexcept;
/// Sets editor.ui_scale; the next frame is drawn at it.
void set_interface_scale(float scale) noexcept;

/// The font file chosen for Chinese and Japanese text; "" for the bundled
/// one.
const char *chosen_cjk_font() noexcept;
/// Chooses the font file for Chinese and Japanese text, "" for the bundled
/// one. The fonts are loaded once, so it is used from the editor's next
/// start.
void choose_cjk_font(const char *path) noexcept;

/// Loads the fonts and applies the look at the display's scale times the
/// interface scale, which becomes editor_session().uiScale. Once, with the
/// ImGui context made and the layout read. Main thread.
void build_editor_look() noexcept;

/// The file the characters of Chinese and Japanese text came from when the
/// look was built; "" when none was found.
const char *loaded_cjk_font() noexcept;

/// Sizes the look again when either scale changed since it was last
/// applied; the layout follows when it is next drawn (draw_dock_space). Main
/// thread, between ImGui frames.
void refresh_editor_scale() noexcept;

} // namespace engine::editor

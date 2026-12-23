// Declares the Entities panel: the open scene's entities as a tree, as
// Unity's Hierarchy and Unreal's Outliner show them.

#pragma once

namespace engine::editor {

/// Draws the Entities panel while it is open (editor_panel_windows.h).
void draw_entities_panel() noexcept;

/// Places the next button beside the last item when it fits within the
/// window's content width, and otherwise leaves it to start the next line,
/// so a row of buttons wraps in a narrow panel instead of clipping.
void same_line_if_button_fits(const char *nextButtonLabel) noexcept;

} // namespace engine::editor

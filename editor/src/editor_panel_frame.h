// Declares how the editor's windows are framed. A docked panel is a card on
// the canvas, with the dock space's gap around it and all four of its
// corners rounded, where ImGui's dock space rounds only the corners on its
// outer edge; its front tab is underlined, in the accent when the panel has
// the keyboard. What floats, a menu, a dialog, a tooltip or a window dragged
// out of the dock, stands on a soft shadow, so it reads as lying over what
// is under it.

#pragma once

#include "imgui.h"

namespace engine::editor {

/// Rounds the corners of every visible panel docked in the dock space
/// `dockspace` by painting the canvas over the outside of each, on the
/// panel's own draw list, so a popup, tooltip or floating window still
/// draws over it. Call once a frame after the panels have drawn and before
/// ImGui::Render; a `dockspace` with no node draws nothing. Main thread.
void frame_docked_panels(ImGuiID dockspace) noexcept;

/// Underlines the front tab of every visible panel docked in `dockspace`,
/// in the accent while its panel has the keyboard, and dims the labels of
/// the tabs behind it. Called where frame_docked_panels is. Main thread.
void mark_front_tabs(ImGuiID dockspace) noexcept;

/// Draws the shadow round every window that floats this frame, outside the
/// window on its own draw list: it falls on what is under the window, and
/// what lies over the window covers it. Call once a frame after everything
/// has drawn and before ImGui::Render. Main thread.
void draw_window_shadows() noexcept;

} // namespace engine::editor

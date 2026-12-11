// Declares how the editor's docked panels are framed: each a card on the
// canvas, with the dock space's gap around it and all four of its corners
// rounded, where ImGui's dock space rounds only the corners on its outer
// edge.

#pragma once

#include "imgui.h"

namespace engine::editor {

/// Rounds the corners of every visible panel docked in the dock space
/// `dockspace` by painting the canvas over the outside of each, on the
/// panel's own draw list, so a popup, tooltip or floating window still
/// draws over it. Call once a frame after the panels have drawn and before
/// ImGui::Render; a `dockspace` with no node draws nothing. Main thread.
void round_docked_panels(ImGuiID dockspace) noexcept;

} // namespace engine::editor

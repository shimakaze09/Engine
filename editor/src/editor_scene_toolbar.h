// The Scene view's tool strip: the transform tools, the handle axes, the
// grid, snapping, the stats overlay and the camera's fly speed, drawn as
// Facet symbol buttons along the top of the Scene view.

#pragma once

namespace engine::editor {

/// Draws the strip at the top of the current window (the Scene view, with
/// no window padding) and leaves the cursor below it, so the view's image
/// starts under the strip. Main thread, inside the Scene view's window.
void draw_scene_tool_strip() noexcept;

} // namespace engine::editor

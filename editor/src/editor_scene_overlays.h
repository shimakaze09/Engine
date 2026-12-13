// The Scene view's overlays, floating over its image on glass as the
// Facet mockup and Unity 6's Scene view overlays sit: the transform tools
// and the handle axes in a rail at the top left; the orientation gizmo at
// the top right (editor_orientation_gizmo.h) with the projection, Persp
// or Ortho, under it, both hidden in a 2D view; the 2D view toggle, the
// grid, snapping, the camera's fly speed and the stats overlay along the
// bottom left; and the selected entity's name and position at the bottom
// right. Every control
// acts on the same session state and actions as its shortcut, so the
// overlays, the keys and the menus never disagree.

#pragma once

#include "imgui.h"

namespace engine::editor {

/// Draws the overlays over the view's image, from `imageMin` (screen
/// coordinates) and `imageSize`, and records where they are for
/// scene_overlay_contains. Main thread, inside the Scene view's window,
/// after the image and the transform gizmo, so they draw over both.
void draw_scene_overlays(ImVec2 imageMin, ImVec2 imageSize) noexcept;

/// Whether the screen point lies on an overlay drawn this frame, where a
/// press belongs to the overlay rather than picking, a marquee or a
/// camera drag. Main thread.
bool scene_overlay_contains(ImVec2 point) noexcept;

} // namespace engine::editor

// The Scene view's camera drive: each frame it steps the view's drag
// state machine (editor_view_drag.h) on the mouse and keys and moves the
// editor camera by the drag and the view's mode. Flythrough, as in Unity,
// starts on a right press over the Scene view and ends on its release
// anywhere, so a drag that leaves the panel keeps flying; Alt+left
// orbits and Alt+middle pans. In an orthographic view the right drag
// orbits rather than flies, and in a 2D view the orbit drags pan, as in
// Unity's Scene view. The wheel zooms whenever the view is hovered and no
// gizmo holds the mouse, during play as well: the Scene view is the
// author's, and the game has its own view.

#pragma once

#include "editor_view_drag.h"

#include "imgui.h"

namespace engine::editor {

/// Drives the editor camera from this frame's input over the Scene image
/// at (imagePos, imageSize), and returns the drag's step, whose openMenu
/// asks the caller to open the Scene view's menu at (menuX, menuY). Main
/// thread, inside the Scene view's window, after its gizmo and overlays
/// so a press they took never starts a drag.
ViewDragStep drive_scene_camera(const ImVec2 &imagePos,
                                const ImVec2 &imageSize) noexcept;

} // namespace engine::editor

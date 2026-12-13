// The Scene view's orientation gizmo, as Blender's, Godot's and Unity's
// viewports have one: the world's X, Y and Z axes drawn from the editor
// camera's view in a corner of the view, the positive ends labelled with
// their letters and the negative ends faint, nearer ends over farther
// ones; clicking an end turns the camera to look at the target from that
// side, and clicking the centre switches between perspective and
// orthographic, as Unity's centre cube does. An axis tripod rather than a
// view cube, which a patent covers.

#pragma once

#include "engine/editor/editor_camera.h"

#include <array>
#include <cstdint>

#include "imgui.h"

namespace engine::editor {

/// One end of one axis as the camera sees it.
struct OrientationArm final {
  /// 0 for X, 1 for Y, 2 for Z.
  std::uint8_t axis = 0U;
  bool positive = true;
  /// Where the end lies from the gizmo's centre, at unit length, in
  /// screen directions: +x right, +y down.
  float x = 0.0F;
  float y = 0.0F;
  /// How far the end points away from the viewer, from -1 (straight at
  /// the viewer) to 1 (straight away).
  float depth = 0.0F;
};

/// The six axis ends as `camera` sees them, farthest first, so drawing
/// them in order puts the nearer over the farther. Pure.
std::array<OrientationArm, 6> orientation_arms(const EditorCamera &camera) noexcept;

/// Turns `camera` about its target to look at it from the `positive` or
/// negative side of `axis` (0 X, 1 Y, 2 Z), keeping the distance; a view
/// along Y stops at the camera's pitch limit, as its orbit does. Pure.
void look_from_axis(EditorCamera &camera, std::uint8_t axis,
                    bool positive) noexcept;

/// Draws the gizmo as a disc of `radius` centred at `centre` (screen
/// coordinates) in the current window. It turns `camera` when an axis
/// end is clicked, and switches its projection when the centre is
/// (set_editor_camera_orthographic); true on that frame. Main thread,
/// inside a window.
bool draw_orientation_gizmo(EditorCamera &camera, ImVec2 centre,
                            float radius) noexcept;

} // namespace engine::editor

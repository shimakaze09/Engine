// Declares how the Scene view's move, rotate and scale gizmo (ImGuizmo)
// looks and behaves: its pixel sizes at the editor's UI scale, its axes'
// colours, and its axes always drawn along their positive directions.

#pragma once

namespace engine::editor {

/// Sets ImGuizmo's line widths and handle sizes for `uiScale`, colours its
/// handles as the editor colours X, Y and Z everywhere else, and keeps
/// every axis handle on its positive side. ImGuizmo otherwise flips an
/// axis pointing away from the camera to its negative side and hatches it
/// in black to say so; an arrow labelled X must point along +X, as Unity's
/// and Unreal's do. ImGuizmo's overall extent is a fraction of the view
/// (SetGizmoSizeClipSpace), so it follows the viewport already. Main
/// thread, with an ImGui context current.
void configure_transform_gizmo(float uiScale) noexcept;

} // namespace engine::editor

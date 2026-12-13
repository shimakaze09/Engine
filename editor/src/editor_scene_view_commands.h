// Declares the console command that reads and sets the Scene view's
// projection and 2D view, so an agent can put the view in the mode it
// needs, and read back the mode it is in, without a toggle's guesswork
// (decision 0027).

#pragma once

namespace engine::editor {

/// Registers `scene_view [mode]`. With no mode it reports the view's
/// mode; with one it sets it, then reports it. The modes:
/// - `perspective` and `orthographic` set a 3D view's projection, ending
///   a 2D view first;
/// - `2d` starts a 2D view and `3d` ends one, restoring the 3D view it
///   replaced (set_editor_camera_2d).
/// The report, printed and returned as a string, is `perspective`,
/// `orthographic` or `2d`. An unknown mode is refused, naming the four.
/// False when the console refuses the registration, as it does a
/// repeated one. Main thread.
bool register_scene_view_command() noexcept;

} // namespace engine::editor

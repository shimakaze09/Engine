// Declares Help > About: which engine this is and the build a bug report
// should name.

#pragma once

namespace engine::editor {

/// Opens the About dialog, drawn by draw_about from this frame on. Main
/// thread, inside a frame, in the window draw_about is called in.
void open_about() noexcept;

/// Draws the About dialog while it is open: the engine's icon, name and
/// version, how the build was made, and a button that copies that as one
/// line (core::engine_build_id). Main thread, inside a frame.
void draw_about() noexcept;

} // namespace engine::editor

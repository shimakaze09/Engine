// The editor window's chrome in Facet: one top bar holding the engine's icon
// and the menus, the play controls centred in a capsule with the simulation
// speed, and on the right the Log's problems not yet seen, "Not saved" once
// a save was refused, and the open project's name, then, while the editor
// draws the window's frame, the window's buttons, the bar being the title
// bar (editor_window_frame.h); and a status bar along the bottom with the
// Log's latest warning or error, the play state, the graphics API and the
// frame rate.

#pragma once

namespace engine::editor {

/// Applies the window frame preference (editor_window_frame.h), then draws
/// the top bar as ImGui's main menu bar, then the document prompts its
/// menus open. Its height comes off the main viewport's work area, so
/// the dock space below starts under it. Once per frame while a project
/// is open; main thread.
void draw_top_bar() noexcept;

/// Draws the status bar along the bottom of the main viewport: the Log's
/// most recent warning or error in its tone, cut to fit (clicking it opens
/// and focuses the Log), and on the right the play state with the
/// simulation speed, the graphics API, the frame rate and, once this
/// session has saved the scene, "Saved HH:MM" on the computer's clock. Its
/// height comes off the work area as the top bar's does. Once per frame
/// while a project is open, before the dock space; main thread.
void draw_status_bar() noexcept;

} // namespace engine::editor

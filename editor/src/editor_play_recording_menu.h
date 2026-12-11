// The Play menu's recording items and the toolbar's REC / REPLAY marker.

#pragma once

namespace engine::editor {

/// Draws the Edit menu's recording items: Record Play, Replay Latest
/// Recording, and a Replay submenu listing the recordings.
void draw_recording_menu_items() noexcept;

/// Draws the top bar's cue while a recording ("REC") or replay ("REPLAY")
/// is open, as text at the cursor the caller placed; draws nothing
/// otherwise.
void draw_recording_status() noexcept;

} // namespace engine::editor

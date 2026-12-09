// The cursor mode the running game asks for, and the rule that applies it:
// the game's mode holds while the game has the player's attention and the
// cursor is Visible otherwise, as Unity's play mode and Godot's running
// game let the cursor go when their window or view loses focus. Scripts
// set the request; the frame pipeline applies it once per frame.

#pragma once

#include "engine/core/platform.h"

namespace engine::core {

/// Records the mode the game wants. It takes effect at the next
/// apply_game_cursor_mode, and lasts until the game changes it or its
/// session ends. Main thread only.
void set_game_cursor_mode(CursorMode mode) noexcept;

/// The mode the game last asked for; Visible until it asks.
CursorMode game_cursor_mode() noexcept;

/// Puts the cursor into the game's mode while `gameHasFocus`, and into
/// Visible otherwise. The platform is called only when that choice
/// changes, so a refused mode is not retried every frame and a focus that
/// returns applies the mode again. Main thread only, once per frame after
/// the events are pumped.
void apply_game_cursor_mode(bool gameHasFocus) noexcept;

/// Forgets the game's request and frees the cursor now, as a session ends:
/// Stop and the pipeline's teardown call it, so the mode a session's
/// scripts asked for ends with them, as Unity's play mode and Unreal's
/// Play In Editor give the cursor back.
void release_game_cursor() noexcept;

/// Parses a script's mode name ("visible", "hidden", "confined",
/// "captured"). False, with `out` unchanged, for any other name or null.
bool parse_cursor_mode(const char *name, CursorMode *out) noexcept;

/// The script name of `mode`, as parse_cursor_mode reads it.
const char *cursor_mode_name(CursorMode mode) noexcept;

} // namespace engine::core

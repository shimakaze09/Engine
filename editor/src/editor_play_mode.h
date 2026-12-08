// Play mode as the editor drives it: entering, pausing, stopping and the
// restore a Stop owes, and the queue of transitions the runtime drains.

#pragma once

#include "engine/runtime/editor_bridge.h"

namespace engine::editor {

/// Enters play mode (captures the play snapshot first).
void start_play_mode() noexcept;
/// Toggles between Playing and Paused: pauses a playing session and
/// resumes a paused one (recording Pause or Resume); no-op while stopped.
void pause_play_mode() noexcept;
/// Stops play mode: records the Stop and owes the restore of the captured
/// pre-play world. The pipeline dispatches the session's end hooks for the
/// Stop and then calls finish_play_stop, so on_end_play reads the world the
/// session ended in, not the authored one.
void stop_play_mode() noexcept;
/// Restores the pre-play world a Stop owes and replays queued
/// apply-to-authored edits; a no-op when no Stop is pending. Called by the
/// pipeline after the end hooks, and directly by a host that runs no
/// pipeline frame.
void finish_play_stop() noexcept;
/// Takes the oldest recorded play transition, or returns false when none
/// is queued. The runtime drains this through the editor bridge; nothing
/// in the editor reads it.
bool consume_play_transition(runtime::PlayTransition *outTransition) noexcept;

} // namespace engine::editor

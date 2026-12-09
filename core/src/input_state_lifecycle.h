// The calls through which the input system (input.cpp) carries device state
// through a frame. Device state applies an event before the action mapper
// and touch see it, so both read state that already includes it.

#pragma once

namespace engine::core {

struct PlatformEvent;

/// Forgets every key, button, axis and connected gamepad, and restarts the
/// step snapshots, as at startup. Main thread only.
void input_state_reset() noexcept;
/// Clears the edges and deltas the previous frame collected.
void input_state_begin_frame() noexcept;
/// Applies one platform event: updates what is down, records the edge and
/// the step event, and emits the event-bus payload. Events of other kinds
/// are ignored.
void input_state_process_event(const PlatformEvent &event) noexcept;
/// Closes the time window the next fixed steps split, at the platform's
/// current tick, since every event this frame's pump delivered came
/// before it.
void input_state_end_frame() noexcept;

} // namespace engine::core

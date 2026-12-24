// Says whether the input log is recording or replaying, for the suites that
// check what starts and ends either.

#pragma once

namespace engine::core {

/// True while a recording is open and has not failed.
bool input_recording_active() noexcept;
/// True while a replay has steps left to give.
bool input_replay_active() noexcept;

} // namespace engine::core

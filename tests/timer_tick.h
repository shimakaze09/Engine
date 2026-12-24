// Steps a World's timers by hand: one advance and one dispatch, as a frame
// of one fixed step does them. A frame that catches up advances once per
// step and dispatches once (timer_cadence_test).

#pragma once

#include <cstddef>

#include "engine/runtime/timer_manager.h"

namespace engine::tests {

/// Advances every timer by `seconds` and runs what came due; returns how
/// many callbacks ran.
inline std::size_t tick_timers(runtime::TimerManager &timers,
                               float seconds) noexcept {
  static_cast<void>(timers.advance(seconds));
  return timers.dispatch();
}

} // namespace engine::tests

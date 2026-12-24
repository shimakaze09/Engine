// The Lua timers' test hook: how many callbacks they hold, for the suites
// that check nothing outlives a scene.

#pragma once

#include <cstddef>

namespace engine::scripting {

/// Lua registry references timer callbacks hold now; a scene transition
/// drains it to zero.
std::size_t active_timer_ref_count() noexcept;

} // namespace engine::scripting

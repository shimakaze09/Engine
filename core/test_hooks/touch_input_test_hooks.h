// Reads the touch table, which the product hands out only through its
// callbacks, for the suites that check when a finger's slot is taken and
// freed.

#pragma once

#include <cstdint>

#include "engine/core/touch_input.h"

namespace engine::core {

/// Fingers the table holds as down.
std::uint32_t active_touch_count() noexcept;
/// Copies the active touch at index; false out of range.
bool get_active_touch(std::uint32_t index, TouchEvent *outTouch) noexcept;
/// True while a finger also drives the mouse.
bool is_touch_mouse_emulation_enabled() noexcept;

} // namespace engine::core

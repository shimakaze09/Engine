// Counts what gameplay registered in the input mapper, for the suites that
// check a run's end leaves none of it behind.

#pragma once

#include <cstddef>

namespace engine::core {

/// Live actions that neither a bindings document nor a rebinding made
/// persistent, which are the ones scripts registered.
std::size_t gameplay_action_count() noexcept;
/// Live axes of the same kind.
std::size_t gameplay_axis_count() noexcept;

} // namespace engine::core

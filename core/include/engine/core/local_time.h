// Converts wall-clock time to the local calendar time the user reads,
// through each platform's thread-safe C library call, so the log's
// timestamps, the editor's dated file names and the Log panel's line
// times all read the clock the same way.

#pragma once

#include <ctime>

namespace engine::core {

/// `when` as local calendar time. A time the platform cannot convert
/// reads as all zeros. Any thread.
std::tm local_time(std::time_t when) noexcept;

/// The local calendar time now. Any thread.
std::tm local_time_now() noexcept;

} // namespace engine::core

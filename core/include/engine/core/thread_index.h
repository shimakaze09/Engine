// Which engine thread is running: 0 for the main thread, 1 and up for the
// job system's workers. Below the job system and the log, so the log can
// stamp a record with its thread without depending on the jobs that set
// it.

#pragma once

#include <cstdint>

namespace engine::core {

/// Stable index of the calling thread (0 = main).
std::uint32_t current_thread_index() noexcept;

/// Names the calling thread for current_thread_index. The job system calls
/// it once on each worker as the worker starts; nothing else should.
void set_current_thread_index(std::uint32_t index) noexcept;

} // namespace engine::core

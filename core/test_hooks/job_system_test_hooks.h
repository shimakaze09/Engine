// Says whether the job system is up, for the suites that check a failed
// start rolls it back and a shutdown closes it.

#pragma once

namespace engine::core {

/// True between a successful initialize_job_system and its shutdown.
bool is_job_system_initialized() noexcept;

} // namespace engine::core

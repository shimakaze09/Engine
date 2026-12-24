// Says whether core is up, for the suites that check a refused or failed
// start closes it again.

#pragma once

namespace engine::core {

/// True between a successful initialize_core and shutdown_core.
bool is_core_initialized() noexcept;

} // namespace engine::core

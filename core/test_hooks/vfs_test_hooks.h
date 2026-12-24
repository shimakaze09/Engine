// Takes one mount away again, for the suites that mount folders in turn; a
// run mounts its content once and drops it all with shutdown_vfs.

#pragma once

namespace engine::core {

/// Removes a mount; false when the prefix is unknown.
bool unmount(const char *virtualPrefix) noexcept;

} // namespace engine::core

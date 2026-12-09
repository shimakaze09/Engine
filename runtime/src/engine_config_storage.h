// The one writable copy of the active configuration, for the bootstrap
// that installs it and resets it. Everything else reads it through
// active_config().

#pragma once

namespace engine {

struct EngineConfig;

/// The active configuration itself. Only engine.cpp writes it: bootstrap
/// installs the adopted configuration, a failed or finished run resets
/// it to the defaults. Main thread only.
EngineConfig &active_config_storage() noexcept;

} // namespace engine

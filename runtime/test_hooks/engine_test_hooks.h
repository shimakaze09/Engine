// What the suites reach of the engine tier: failing one stage of the next
// bootstrap, and whether a bootstrap is open.

#pragma once

namespace engine {

/// The next bootstrap fails at `stage` through that stage's own failure
/// path; consumed once. The stages, in the order bootstrap opens them, are
/// "core", "mount", "render device", "editor bridge", "scripting", "audio"
/// and "texture system". The string is borrowed until the stage is reached.
void inject_bootstrap_failure(const char *stage) noexcept;

/// True between a successful bootstrap and its shutdown.
bool is_bootstrapped() noexcept;

} // namespace engine

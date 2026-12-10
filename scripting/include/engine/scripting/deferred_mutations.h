// The world mutations scripts queue while the world is not accepting
// them, and the call that applies them.

#pragma once

namespace engine::scripting {

/// Applies queued script-side world mutations. Call once per frame while
/// the world is in its Input phase.
void flush_deferred_mutations() noexcept;

} // namespace engine::scripting

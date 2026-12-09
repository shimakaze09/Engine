// What the blocked-body warning has reported so far, for tools and tests
// that check it fired. The warning itself (physics.blocked_warn_steps)
// runs inside contact resolution.

#pragma once

#include <cstdint>

namespace engine::physics {

class PhysicsWorldView;

// Blocked-body warning diagnostic ---------------------------------------------
/// Counters published by the blocked-body warning (physics.blocked_warn_steps):
/// total warnings emitted plus the blocked entity and blocking-partner
/// indices from the most recent warning (0 when unknown).
struct BlockedBodyWarningStats final {
  std::uint32_t totalWarnings = 0U;
  std::uint32_t lastBlockedEntityIndex = 0U;
  std::uint32_t lastBlockingEntityIndex = 0U;
};
/// Returns the world's blocked-body warning counters.
BlockedBodyWarningStats
blocked_body_warning_stats(const PhysicsWorldView &world) noexcept;

} // namespace engine::physics

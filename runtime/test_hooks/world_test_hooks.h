// What the suites read of a World that its callers have no use for: the
// count that shows a subtree operation costs the subtree, not the world.

#pragma once

#include <cstdint>

#include "engine/runtime/world.h"

namespace engine::runtime {

struct WorldTestAccess final {
  /// Hierarchy nodes touched so far by subtree walks, child walks and link
  /// rebuilds.
  static std::uint64_t hierarchy_visits(const World &world) noexcept {
    return world.m_hierarchyVisits.total();
  }
};

} // namespace engine::runtime

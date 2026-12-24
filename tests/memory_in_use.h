// Reads one tag of the memory tracker's snapshot, which the editor's Memory
// table draws, for the suites that check what an owner reports.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/mem_tracker.h"

namespace engine::tests {

/// Bytes reported under `tag` and not given back.
inline std::int64_t memory_in_use(core::MemTag tag) noexcept {
  core::MemTagSnapshot tags[core::kMemTagCount] = {};
  core::mem_tracker_snapshot(tags, core::kMemTagCount);
  return tags[static_cast<std::size_t>(tag)].currentBytes;
}

} // namespace engine::tests

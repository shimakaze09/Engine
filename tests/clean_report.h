// Says whether a load's validation report found nothing at all.

#pragma once

#include "engine/core/validation_report.h"

namespace engine::tests {

/// True when nothing was found and nothing was dropped.
inline bool is_clean(const core::ValidationReport &report) noexcept {
  return (report.count == 0U) && (report.dropped == 0U);
}

} // namespace engine::tests

// Counts a locator's services, for the suites that check a run registers
// and removes each exactly once.

#pragma once

#include <cstddef>

#include "engine/core/service_locator.h"

namespace engine::core {

struct ServiceLocatorTestAccess final {
  static std::size_t count(const ServiceLocator &locator) noexcept {
    return locator.m_count;
  }
};

} // namespace engine::core

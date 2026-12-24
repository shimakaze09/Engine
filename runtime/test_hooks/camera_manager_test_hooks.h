// Counts a camera manager's live shakes, for the suites that check when a
// shake ends.

#pragma once

#include <algorithm>
#include <cstddef>
#include <iterator>

#include "engine/runtime/camera_manager.h"

namespace engine::runtime {

struct CameraManagerTestAccess final {
  static std::size_t shake_count(const CameraManager &cameras) noexcept {
    return static_cast<std::size_t>(std::count_if(
        std::begin(cameras.m_shakes), std::end(cameras.m_shakes),
        [](const CameraShakeEntry &shake) noexcept { return shake.active; }));
  }
};

} // namespace engine::runtime

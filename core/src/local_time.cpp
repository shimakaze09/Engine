// Implements the local calendar time declared in local_time.h with
// localtime_s on Windows and localtime_r elsewhere: std::localtime shares
// one buffer across threads, and MSVC rejects it as unsafe.

#include "engine/core/local_time.h"

namespace engine::core {

std::tm local_time(std::time_t when) noexcept {
  std::tm local{};
#if defined(_WIN32)
  if (localtime_s(&local, &when) != 0) {
    local = std::tm{};
  }
#else
  if (localtime_r(&when, &local) == nullptr) {
    local = std::tm{};
  }
#endif
  return local;
}

std::tm local_time_now() noexcept { return local_time(std::time(nullptr)); }

} // namespace engine::core

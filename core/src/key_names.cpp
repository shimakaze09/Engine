// Looks keys up by the names kKeyNames gives them.

#include "engine/core/key_names.h"

#include <cstring>

namespace engine::core {

bool key_from_name(const char *name, KeyScancode *out) noexcept {
  if ((name == nullptr) || (out == nullptr)) {
    return false;
  }
  for (const KeyName &key : kKeyNames) {
    if (std::strcmp(key.name, name) == 0) {
      *out = key.scancode;
      return true;
    }
  }
  return false;
}

} // namespace engine::core

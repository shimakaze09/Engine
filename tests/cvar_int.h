// Sets an integer console variable the way a running engine sets one: as
// text, read by the variable's own type, as the console's `set` does.

#pragma once

#include <cstdio>

#include "engine/core/cvar.h"

namespace engine::tests {

/// False when no variable has the name or its type cannot hold a number.
inline bool set_cvar_int(const char *name, int value) noexcept {
  char text[16] = {};
  std::snprintf(text, sizeof(text), "%d", value);
  return core::cvar_set_from_string(name, text);
}

} // namespace engine::tests

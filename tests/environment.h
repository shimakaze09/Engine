// Sets an environment variable of the running test, which the engine reads
// when it needs it and the programs the test starts inherit.

#pragma once

#include <cstdlib>

namespace engine::tests {

/// Gives the variable `name` the value `value`, which "" removes, as Windows
/// does with an empty one. False when the system refuses. Main thread, while
/// no other reads the environment.
inline bool set_environment(const char *name, const char *value) noexcept {
#if defined(_WIN32)
  return _putenv_s(name, value) == 0;
#else
  return ((value[0] == '\0') ? unsetenv(name) : setenv(name, value, 1)) == 0;
#endif
}

} // namespace engine::tests

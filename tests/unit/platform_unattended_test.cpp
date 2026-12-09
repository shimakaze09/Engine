// An unattended run never waits for a click: platform_set_unattended and
// the ENGINE_UNATTENDED environment variable each mark the run unattended,
// "0" leaves it attended, and an unattended platform_show_error_box
// returns at once rather than opening a modal box no one will close (a
// CI step, a test, a server or an AI agent driving the engine). The
// executables set it for --headless and --max-frames.

#include "engine/core/platform.h"

#include <SDL3/SDL.h>

#include <cstdio>

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

} // namespace

/// Runs this executable or test program.
int main() {
  using namespace engine::core;
  CHECK(SDL_unsetenv_unsafe("ENGINE_UNATTENDED") == 0, "a clean environment");
  CHECK(!platform_unattended(), "a run is attended by default");

  CHECK(SDL_setenv_unsafe("ENGINE_UNATTENDED", "1", 1) == 0, "set the variable");
  CHECK(platform_unattended(), "ENGINE_UNATTENDED marks the run unattended");
  CHECK(SDL_setenv_unsafe("ENGINE_UNATTENDED", "0", 1) == 0, "set it to 0");
  CHECK(!platform_unattended(), "ENGINE_UNATTENDED=0 leaves it attended");
  CHECK(SDL_unsetenv_unsafe("ENGINE_UNATTENDED") == 0, "unset it");

  platform_set_unattended(true);
  CHECK(platform_unattended(), "the executables' switch marks it unattended");
  // With a display this would open a modal box and the test would wait
  // for ctest's timeout; unattended, it returns.
  platform_show_error_box("platform unattended test", "never shown");
  platform_set_unattended(false);
  CHECK(!platform_unattended(), "and can clear it");

  if (g_failures != 0) {
    std::fprintf(stderr, "platform_unattended_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::printf("platform_unattended_test: all checks passed\n");
  return 0;
}

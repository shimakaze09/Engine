// The cursor a game asks for (#896): the platform holds the mode it is
// given until focus loss or shutdown lets it go, and the game's request is
// applied only while the game has focus, Visible otherwise, and applied
// again when focus returns. A camera drag and a game's capture share the
// one relative-motion switch, so ending the drag must not end the game's
// capture.
//
// Headless there is no cursor to draw, so the platform records the mode;
// the focus events go through the real pump. What SDL is told on a real
// window is engine_unit_platform_cursor_window's to check.

#include "engine/core/game_cursor.h"
#include "engine/core/platform.h"
#include "engine/core/platform_event.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>

namespace {

using engine::core::CursorMode;

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

/// Queues a focus event and drains the pump, as a frame's input stage does.
void deliver_focus(bool gained) noexcept {
  SDL_Event event{};
  event.type =
      gained ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
  CHECK(SDL_PushEvent(&event), "a focus event is queued");
  engine::core::PlatformEvent polled{};
  while (engine::core::platform_poll_event(&polled)) {
  }
}

/// One frame's cursor rule with the window's focus as the game's.
void apply_frame() noexcept {
  engine::core::apply_game_cursor_mode(
      engine::core::platform_window_focused());
}

void check_names() noexcept {
  using namespace engine::core;
  CursorMode mode = CursorMode::Hidden;
  CHECK(parse_cursor_mode("captured", &mode) && (mode == CursorMode::Captured),
        "captured parses");
  CHECK(parse_cursor_mode("visible", &mode) && (mode == CursorMode::Visible),
        "visible parses");
  CHECK(!parse_cursor_mode("locked", &mode) && (mode == CursorMode::Visible),
        "an unknown name is refused and changes nothing");
  CHECK(!parse_cursor_mode(nullptr, &mode), "no name is refused");
  constexpr CursorMode kModes[] = {CursorMode::Visible, CursorMode::Hidden,
                                   CursorMode::Confined, CursorMode::Captured};
  for (const CursorMode each : kModes) {
    CursorMode parsed = CursorMode::Visible;
    CHECK(parse_cursor_mode(cursor_mode_name(each), &parsed) &&
              (parsed == each),
          "every mode's name parses back to it");
  }
}

void check_platform_holds() noexcept {
  using namespace engine::core;
  CHECK(platform_cursor_mode() == CursorMode::Visible, "the cursor starts free");
  CHECK(platform_window_focused(), "a new window has focus");
  CHECK(platform_set_cursor_mode(CursorMode::Confined), "confined applies");
  CHECK(platform_cursor_mode() == CursorMode::Confined, "and is held");
  CHECK(platform_set_cursor_mode(CursorMode::Captured), "captured applies");

  // A drag inside a captured game ends without ending the capture.
  CHECK(platform_begin_mouse_capture(), "a drag captures the mouse");
  platform_end_mouse_capture(5.0F, 5.0F);
  CHECK(platform_cursor_mode() == CursorMode::Captured,
        "ending a drag keeps the game's capture");

  deliver_focus(false);
  CHECK(!platform_window_focused(), "the focus loss is seen");
  CHECK(platform_cursor_mode() == CursorMode::Visible,
        "a focus loss lets the cursor go");
  deliver_focus(true);
  CHECK(platform_window_focused(), "the focus return is seen");
  CHECK(platform_cursor_mode() == CursorMode::Visible,
        "the platform does not take the cursor back by itself");
}

void check_game_rule() noexcept {
  using namespace engine::core;
  CHECK(game_cursor_mode() == CursorMode::Visible, "a game asks for nothing");
  set_game_cursor_mode(CursorMode::Captured);
  CHECK(platform_cursor_mode() == CursorMode::Visible,
        "a request waits for the frame's rule");
  apply_frame();
  CHECK(platform_cursor_mode() == CursorMode::Captured,
        "with focus the game's mode holds");

  deliver_focus(false);
  apply_frame();
  CHECK(platform_cursor_mode() == CursorMode::Visible,
        "without focus the cursor is free");
  deliver_focus(true);
  apply_frame();
  CHECK(platform_cursor_mode() == CursorMode::Captured,
        "focus returning applies the game's mode again");

  set_game_cursor_mode(CursorMode::Hidden);
  apply_frame();
  CHECK(platform_cursor_mode() == CursorMode::Hidden,
        "a changed request applies at the next frame");
  set_game_cursor_mode(CursorMode::Visible);
  apply_frame();
  CHECK(platform_cursor_mode() == CursorMode::Visible,
        "the game can give the cursor back");
}

} // namespace

/// Runs this executable or test program.
int main() {
  using namespace engine::core;
  check_names();
  CHECK(!platform_set_cursor_mode(CursorMode::Captured),
        "with no window there is no cursor to hold");

  PlatformConfig config{};
  config.headless = true;
  config.title = "platform cursor test";
  if (!initialize_platform(config)) {
    std::fprintf(stderr, "FAIL: headless platform\n");
    return 2;
  }
  check_platform_holds();
  check_game_rule();

  CHECK(platform_set_cursor_mode(CursorMode::Captured), "held at shutdown");
  shutdown_platform();
  CHECK(platform_cursor_mode() == CursorMode::Visible,
        "shutdown lets the cursor go");
  CHECK(!platform_window_focused(), "no window has no focus");

  if (g_failures != 0) {
    std::fprintf(stderr, "platform_cursor_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("platform_cursor_test: all checks passed\n");
  return 0;
}

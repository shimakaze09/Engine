// The cursor modes on a real window (#896): each mode puts SDL's own
// relative-motion, grab and cursor-visibility state where the mode says,
// a camera drag inside a captured game leaves the capture on, and a focus
// loss turns all three off. engine_unit_platform_cursor runs headless,
// where the platform records the mode without calling SDL; this suite runs
// where there is a desktop to make the calls against — the Windows and
// macOS runners, and Linux under the CI's virtual X display.
//
// SDL keeps each of these per window and applies them to the OS only
// while the window holds input focus, which a CI window cannot be relied
// on to get; what is checked is the state SDL will apply, which is the
// platform layer's whole part. SDL_GetWindowMouseGrab answers whether the
// grab is applied now, so a window without focus (macOS's runner) reads
// false whatever was asked; the request is the window's
// SDL_WINDOW_MOUSE_GRABBED flag.

#include "engine/core/platform.h"
#include "engine/core/platform_event.h"

#include <SDL3/SDL.h>

#include <cstdio>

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

/// The SDL state a cursor mode puts a window in.
struct SdlCursorState final {
  bool relative = false;
  bool grabbed = false;
  bool shown = true;
};

/// The engine's window: the platform creates exactly one.
SDL_Window *platform_window() noexcept {
  int count = 0;
  SDL_Window **windows = SDL_GetWindows(&count);
  SDL_Window *window = (count == 1) ? windows[0] : nullptr;
  SDL_free(static_cast<void *>(windows));
  return window;
}

SdlCursorState read_sdl_state(SDL_Window *window) noexcept {
  SdlCursorState state{};
  state.relative = SDL_GetWindowRelativeMouseMode(window);
  state.grabbed = (SDL_GetWindowFlags(window) & SDL_WINDOW_MOUSE_GRABBED) != 0U;
  state.shown = SDL_CursorVisible();
  return state;
}

bool sdl_state_is(SDL_Window *window, bool relative, bool grabbed,
                  bool shown) noexcept {
  const SdlCursorState state = read_sdl_state(window);
  const bool matches = (state.relative == relative) &&
                       (state.grabbed == grabbed) && (state.shown == shown);
  if (!matches) {
    std::fprintf(stderr,
                 "  SDL holds relative %d, grabbed %d, shown %d; expected "
                 "%d, %d, %d\n",
                 state.relative, state.grabbed, state.shown, relative,
                 grabbed, shown);
  }
  return matches;
}

/// True where no window can be made, so the suite skips rather than fails:
/// a Linux runner with neither an X nor a Wayland display.
bool no_display_here() noexcept {
#if defined(__linux__)
  return (SDL_getenv("DISPLAY") == nullptr) &&
         (SDL_getenv("WAYLAND_DISPLAY") == nullptr);
#else
  return false;
#endif
}

void check_each_mode(SDL_Window *window) noexcept {
  using engine::core::platform_set_cursor_mode;
  CHECK(sdl_state_is(window, false, false, true), "a new window's cursor");
  CHECK(platform_set_cursor_mode(CursorMode::Hidden), "hidden applies");
  CHECK(sdl_state_is(window, false, false, false), "hidden hides the cursor");
  CHECK(platform_set_cursor_mode(CursorMode::Confined), "confined applies");
  CHECK(sdl_state_is(window, false, true, true),
        "confined grabs the mouse and shows the cursor");
  CHECK(platform_set_cursor_mode(CursorMode::Captured), "captured applies");
  CHECK(sdl_state_is(window, true, false, false),
        "captured turns relative motion on, the grab off, the cursor off");
  CHECK(platform_set_cursor_mode(CursorMode::Visible), "visible applies");
  CHECK(sdl_state_is(window, false, false, true), "visible frees it all");
}

void check_drag_inside_capture(SDL_Window *window) noexcept {
  using namespace engine::core;
  CHECK(platform_set_cursor_mode(CursorMode::Captured), "a game captures");
  CHECK(platform_begin_mouse_capture(), "a camera drag starts");
  platform_end_mouse_capture(4.0F, 4.0F);
  CHECK(SDL_GetWindowRelativeMouseMode(window),
        "the drag's end leaves the game's relative motion on");
  CHECK(platform_set_cursor_mode(CursorMode::Visible), "the game lets go");
  CHECK(platform_begin_mouse_capture(), "a drag in a free cursor");
  CHECK(platform_set_cursor_mode(CursorMode::Visible), "visible mid-drag");
  CHECK(SDL_GetWindowRelativeMouseMode(window),
        "a mode change mid-drag keeps the drag's relative motion");
  platform_end_mouse_capture(4.0F, 4.0F);
  CHECK(!SDL_GetWindowRelativeMouseMode(window), "the drag's end frees it");
}

void check_focus_loss(SDL_Window *window) noexcept {
  using namespace engine::core;
  CHECK(platform_set_cursor_mode(CursorMode::Confined), "confined again");
  SDL_Event event{};
  event.type = SDL_EVENT_WINDOW_FOCUS_LOST;
  event.window.windowID = SDL_GetWindowID(window);
  CHECK(SDL_PushEvent(&event), "a focus loss is queued");
  PlatformEvent polled{};
  while (platform_poll_event(&polled)) {
  }
  CHECK(platform_cursor_mode() == CursorMode::Visible,
        "the platform lets the cursor go");
  CHECK(sdl_state_is(window, false, false, true),
        "and SDL's state follows it");
}

} // namespace

/// Runs this executable or test program.
int main() {
  using namespace engine::core;
  if (no_display_here()) {
    std::printf("SKIPPED: no X or Wayland display for a real window; CI runs "
                "this suite under its virtual display\n");
    return 0;
  }
  PlatformConfig config{};
  config.width = 320;
  config.height = 240;
  config.title = "platform cursor window test";
  if (!initialize_platform(config)) {
    std::fprintf(stderr, "FAIL: a real window (%s)\n", SDL_GetError());
    return 1;
  }
  // A hidden window only queues a grab until it is shown; the engine shows
  // its window after the first presented frames, before a game runs.
  for (int present = 0; present < kPresentsBeforeWindowShown; ++present) {
    platform_note_frame_presented();
  }
  CHECK(platform_window_revealed(), "the window is shown");
  // Showing a window completes asynchronously on some backends (Cocoa):
  // until it has, SDL still counts the window hidden and only queues a
  // grab. Wait for it, as a frame's event pump would.
  CHECK(SDL_SyncWindow(platform_window()), "the window's state settles");
  SDL_Window *window = platform_window();
  if (window == nullptr) {
    std::fprintf(stderr, "FAIL: the platform's window is not SDL's only one\n");
    shutdown_platform();
    return 1;
  }
  std::printf("video driver: %s\n", SDL_GetCurrentVideoDriver());
  check_each_mode(window);
  check_drag_inside_capture(window);
  check_focus_loss(window);
  shutdown_platform();

  if (g_failures != 0) {
    std::fprintf(stderr, "platform_cursor_window_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::printf("platform_cursor_window_test: all checks passed\n");
  return 0;
}

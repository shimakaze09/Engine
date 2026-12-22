// The app-drawn frame on a real window: turning it on takes the OS frame
// off (SDL's borderless flag) and turning it off gives it back, and the
// close button's command reaches the app as the same Quit event the OS's
// close button sends, so the editor's unsaved-changes prompt runs for it.
// A splash is on screen from its first frame, never before it. Taken over
// while the window is a splash, as the editor's first frame does, the frame
// is still the app's once the splash ends, and the window has exactly the
// size it had before it and any size applied to it later. Minimized, a
// window whose frame the app draws is still drawn at the size it had, not
// at the title bar's one Windows shrinks it to (#1633).
// engine_unit_platform_window_frame covers the hit classification and the
// headless refusals; this suite runs where there is a desktop, Linux under
// the CI's virtual X display.

#include "engine/core/platform.h"
#include "engine/core/platform_event.h"
#include "engine/core/platform_window_frame.h"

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

/// The engine's window: the platform creates exactly one.
SDL_Window *platform_window() noexcept {
  int count = 0;
  SDL_Window **windows = SDL_GetWindows(&count);
  SDL_Window *window = (count == 1) ? windows[0] : nullptr;
  SDL_free(static_cast<void *>(windows));
  return window;
}

bool borderless(SDL_Window *window) noexcept {
  return (SDL_GetWindowFlags(window) & SDL_WINDOW_BORDERLESS) != 0U;
}

bool on_screen(SDL_Window *window) noexcept {
  return (SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN) == 0U;
}

bool sized(int width, int height) noexcept {
  engine::core::WindowGeometry now{};
  return engine::core::platform_window_geometry(&now) && (now.width == width) &&
         (now.height == height);
}

/// Sizes a runner's 1024 x 768 display holds whole, so none is fitted.
void check_frame_taken_behind_splash(SDL_Window *window) {
  using namespace engine::core;
  CHECK(platform_apply_window_geometry(WindowGeometry{800, 600, false}) &&
            sized(800, 600),
        "the window has a size of its own");
  CHECK(platform_begin_splash(300, 200), "the window becomes a splash");
  CHECK(!on_screen(window), "a splash with nothing drawn on it stays hidden");
  platform_note_frame_presented();
  CHECK(on_screen(window), "its first frame shows it");
  CHECK(platform_set_custom_frame(true), "the app takes its frame over");
  platform_end_splash();
  CHECK(borderless(window) && platform_custom_frame(),
        "the frame is still the app's once the splash ends");
  CHECK(sized(800, 600), "the window has the size it had before the splash");
  CHECK(platform_apply_window_geometry(WindowGeometry{900, 640, false}) &&
            sized(900, 640),
        "a size applied after the splash is the size it has");
  CHECK(platform_set_custom_frame(false), "the frame is given back again");
}

/// A window manager may ignore the command, as a virtual display without
/// one does; the size then stays as it was all the more.
void check_size_while_minimized(SDL_Window *window) {
  using namespace engine::core;
  // Windows minimizes only a window that is on screen.
  for (int i = 0; i < kPresentsBeforeWindowShown; ++i) {
    platform_note_frame_presented();
  }
  CHECK(on_screen(window), "the first frames drawn show the window");
  CHECK(platform_set_custom_frame(true), "the app takes the frame over");
  int width = 0;
  int height = 0;
  render_drawable_size(&width, &height);
  CHECK((width > 0) && (height > 0), "the window is drawn at some size");
  CHECK(platform_window_command(WindowCommand::Minimize),
        "the minimize command is sent");
  static_cast<void>(SDL_SyncWindow(window));
  std::printf("minimized: %s\n",
              ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0U)
                  ? "yes"
                  : "no, the command was ignored");
  int minimizedWidth = 0;
  int minimizedHeight = 0;
  render_drawable_size(&minimizedWidth, &minimizedHeight);
  CHECK((minimizedWidth == width) && (minimizedHeight == height),
        "a minimized window is drawn at the size it had");
  static_cast<void>(SDL_RestoreWindow(window));
  static_cast<void>(SDL_SyncWindow(window));
  render_drawable_size(&minimizedWidth, &minimizedHeight);
  CHECK((minimizedWidth == width) && (minimizedHeight == height),
        "and at that size once it is back");
  CHECK(platform_set_custom_frame(false), "the frame is given back again");
}

bool no_display_here() noexcept {
#if defined(__linux__)
  return (SDL_getenv("DISPLAY") == nullptr) &&
         (SDL_getenv("WAYLAND_DISPLAY") == nullptr);
#else
  return false;
#endif
}

/// Whether the event queue holds a Quit, draining it.
bool quit_queued() noexcept {
  bool quit = false;
  engine::core::PlatformEvent event{};
  while (engine::core::platform_poll_event(&event)) {
    quit = quit || (event.kind == engine::core::PlatformEventKind::Quit);
  }
  return quit;
}

} // namespace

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
  config.title = "platform window frame test";
  if (!initialize_platform(config)) {
    std::fprintf(stderr, "FAIL: a real window (%s)\n", SDL_GetError());
    return 1;
  }
  SDL_Window *window = platform_window();
  if (window == nullptr) {
    std::fprintf(stderr, "FAIL: the platform's window is not SDL's only one\n");
    shutdown_platform();
    return 1;
  }
  std::printf("video driver: %s\n", SDL_GetCurrentVideoDriver());
  CHECK(!borderless(window) && !platform_custom_frame(),
        "a window starts with the OS frame");
  CHECK(platform_set_custom_frame(true), "the frame is taken over");
  CHECK(borderless(window) && platform_custom_frame(),
        "the OS frame is off while the app draws it");
  CHECK(platform_set_custom_frame(false), "the frame is given back");
  CHECK(!borderless(window) && !platform_custom_frame(),
        "the OS frame is back");
  check_frame_taken_behind_splash(window);
  check_size_while_minimized(window);
  static_cast<void>(quit_queued());
  CHECK(platform_window_command(WindowCommand::Close),
        "the close command is sent");
  CHECK(quit_queued(), "closing posts the OS close button's Quit");
  shutdown_platform();

  if (g_failures != 0) {
    std::fprintf(stderr, "platform_window_frame_window_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::printf("platform_window_frame_window_test: all checks passed\n");
  return 0;
}

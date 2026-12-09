// The platform layer's hold on the mouse: the camera-drag capture the
// editor's views take, and the cursor mode a game asks for — shown,
// hidden, confined to the window or captured for relative motion — with
// the SDL calls behind both. Focus loss and shutdown give every hold up
// through let_cursor_go, so no capture outlives the window's attention.

#include "engine/core/platform.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif
#include <SDL3/SDL.h>

#include <cstdio>

#include "engine/core/logging.h"
#include "engine/core/thread_affinity.h"
#include "platform_internal.h"

namespace engine::core {

using platform_detail::g_headless;
using platform_detail::g_window;
using platform_detail::log_sdl_error;

namespace {

/// platform_begin_mouse_capture holds the mouse; whether its first refusal
/// has been logged.
bool g_mouseCaptured = false;
bool g_mouseCaptureRefusalLogged = false;
/// The mode platform_set_cursor_mode last put the cursor in; whether its
/// first refusal has been logged.
CursorMode g_cursorMode = CursorMode::Visible;
bool g_cursorModeRefusalLogged = false;

/// Logs the first refusal of a kind, with SDL's reason.
void log_first_refusal(bool *logged, const char *what) noexcept {
  if (*logged) {
    return;
  }
  *logged = true;
  char buffer[256] = {};
  std::snprintf(buffer, sizeof(buffer), "%s (%s)", what, SDL_GetError());
  log_message(LogLevel::Warning, "platform", buffer);
}

/// Lets a held mouse go. With `restore`, the cursor is first put at
/// (x, y): SDL records a warp made in relative mode and moves the cursor
/// there as relative mode ends, so it reappears once, in place.
void release_mouse_capture(bool restore, float x, float y) noexcept {
  if (!g_mouseCaptured) {
    return;
  }
  g_mouseCaptured = false;
  if (g_window == nullptr) {
    return;
  }
  // Headless the warp still moves SDL's own record of the cursor, which
  // is how a test sees where a drag put it back.
  if (restore) {
    SDL_WarpMouseInWindow(g_window, x, y);
  }
  if (g_headless || (g_cursorMode == CursorMode::Captured)) {
    return;
  }
  if (!SDL_SetWindowRelativeMouseMode(g_window, false)) {
    log_sdl_error("failed to release the mouse");
  }
}

/// Puts SDL's cursor into `mode`. Relative motion stays on while a drag
/// capture holds the mouse, whatever the mode.
bool apply_sdl_cursor_mode(CursorMode mode) noexcept {
  const bool relative = (mode == CursorMode::Captured) || g_mouseCaptured;
  const bool shown =
      (mode == CursorMode::Visible) || (mode == CursorMode::Confined);
  bool applied = SDL_SetWindowRelativeMouseMode(g_window, relative);
  applied =
      SDL_SetWindowMouseGrab(g_window, mode == CursorMode::Confined) && applied;
  applied = (shown ? SDL_ShowCursor() : SDL_HideCursor()) && applied;
  return applied;
}

} // namespace

namespace platform_detail {

void let_cursor_go() noexcept {
  release_mouse_capture(false, 0.0F, 0.0F);
  if (g_cursorMode == CursorMode::Visible) {
    return;
  }
  g_cursorMode = CursorMode::Visible;
  if ((g_window != nullptr) && !g_headless &&
      !apply_sdl_cursor_mode(CursorMode::Visible)) {
    log_sdl_error("failed to free the cursor");
  }
}

void reset_cursor_state() noexcept {
  let_cursor_go();
  g_mouseCaptureRefusalLogged = false;
  g_cursorModeRefusalLogged = false;
}

} // namespace platform_detail

bool platform_begin_mouse_capture() noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  if (g_mouseCaptured) {
    return true;
  }
  if (g_window == nullptr) {
    return false;
  }
  if (!g_headless && !SDL_SetWindowRelativeMouseMode(g_window, true)) {
    log_first_refusal(&g_mouseCaptureRefusalLogged,
                      "the mouse cannot be captured; camera drags stop at "
                      "the screen edge");
    return false;
  }
  g_mouseCaptured = true;
  return true;
}

void platform_end_mouse_capture(float x, float y) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  release_mouse_capture(true, x, y);
}

bool platform_mouse_captured() noexcept { return g_mouseCaptured; }

bool platform_set_cursor_mode(CursorMode mode) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  if (g_window == nullptr) {
    return false;
  }
  if (!g_headless && !apply_sdl_cursor_mode(mode)) {
    log_first_refusal(&g_cursorModeRefusalLogged,
                      "the cursor mode cannot be applied; it stays visible "
                      "and free");
    static_cast<void>(apply_sdl_cursor_mode(CursorMode::Visible));
    g_cursorMode = CursorMode::Visible;
    return false;
  }
  g_cursorMode = mode;
  return true;
}

CursorMode platform_cursor_mode() noexcept { return g_cursorMode; }

} // namespace engine::core

// Implements the app-drawn window frame declared in
// platform_window_frame.h on SDL: SDL_SetWindowBordered drops the OS
// frame (on Windows SDL keeps the caption and thick-frame styles and only
// gives the client area the whole window, so snapping, the minimize and
// maximize animations and the taskbar's menu still work), and
// SDL_SetWindowHitTest asks classify_window_hit where each press lands.

#include "engine/core/platform_window_frame.h"

#include "engine/core/logging.h"
#include "platform_internal.h"

#include <SDL3/SDL.h>

namespace engine::core {

namespace {

using platform_detail::g_window;

/// The layout the hit test reads; written and read on the main thread.
WindowFrameLayout g_layout{};
bool g_customFrame = false;

/// How far in from a restored window's edge a press resizes it, in
/// window units at a scale of 1: the thickness of Windows 10's own sizing
/// border.
constexpr float kResizeBorder = 6.0F;

bool inside(const WindowRect &rect, float x, float y) noexcept {
  return (x >= rect.x) && (y >= rect.y) && (x < (rect.x + rect.width)) &&
         (y < (rect.y + rect.height));
}

/// The resize edge or corner the point is on, or Client when none.
WindowHit resize_hit(float x, float y, const WindowHitArea &area) noexcept {
  const bool left = x < area.border;
  const bool right = x >= (area.width - area.border);
  const bool top = y < area.border;
  const bool bottom = y >= (area.height - area.border);
  if (top) {
    return left ? WindowHit::ResizeTopLeft
                : (right ? WindowHit::ResizeTopRight : WindowHit::ResizeTop);
  }
  if (bottom) {
    return left ? WindowHit::ResizeBottomLeft
                : (right ? WindowHit::ResizeBottomRight
                         : WindowHit::ResizeBottom);
  }
  if (left) {
    return WindowHit::ResizeLeft;
  }
  return right ? WindowHit::ResizeRight : WindowHit::Client;
}

SDL_HitTestResult to_sdl(WindowHit hit) noexcept {
  switch (hit) {
  case WindowHit::Caption:
    return SDL_HITTEST_DRAGGABLE;
  case WindowHit::ResizeTopLeft:
    return SDL_HITTEST_RESIZE_TOPLEFT;
  case WindowHit::ResizeTop:
    return SDL_HITTEST_RESIZE_TOP;
  case WindowHit::ResizeTopRight:
    return SDL_HITTEST_RESIZE_TOPRIGHT;
  case WindowHit::ResizeRight:
    return SDL_HITTEST_RESIZE_RIGHT;
  case WindowHit::ResizeBottomRight:
    return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
  case WindowHit::ResizeBottom:
    return SDL_HITTEST_RESIZE_BOTTOM;
  case WindowHit::ResizeBottomLeft:
    return SDL_HITTEST_RESIZE_BOTTOMLEFT;
  case WindowHit::ResizeLeft:
    return SDL_HITTEST_RESIZE_LEFT;
  case WindowHit::Client:
    break;
  }
  return SDL_HITTEST_NORMAL;
}

bool window_maximized(SDL_Window *window) noexcept {
  return (SDL_GetWindowFlags(window) &
          (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)) != 0U;
}

SDL_HitTestResult SDLCALL hit_test(SDL_Window *window, const SDL_Point *point,
                                   void *) noexcept {
  int width = 0;
  int height = 0;
  if ((point == nullptr) || !SDL_GetWindowSize(window, &width, &height)) {
    return SDL_HITTEST_NORMAL;
  }
  const float scale = SDL_GetWindowDisplayScale(window);
  WindowHitArea area{};
  area.width = static_cast<float>(width);
  area.height = static_cast<float>(height);
  area.border = kResizeBorder * ((scale > 0.0F) ? scale : 1.0F);
  area.maximized = window_maximized(window);
  return to_sdl(classify_window_hit(static_cast<float>(point->x),
                                    static_cast<float>(point->y), area,
                                    g_layout));
}

/// Gives the frame back to the OS; both calls are attempted so neither
/// half is left behind.
bool restore_system_frame() noexcept {
  const bool bordered = SDL_SetWindowBordered(g_window, true);
  const bool unhooked = SDL_SetWindowHitTest(g_window, nullptr, nullptr);
  return bordered && unhooked;
}

} // namespace

WindowHit classify_window_hit(float x, float y, const WindowHitArea &area,
                              const WindowFrameLayout &layout) noexcept {
  if (!area.maximized) {
    const WindowHit edge = resize_hit(x, y, area);
    if (edge != WindowHit::Client) {
      return edge;
    }
  }
  if (!inside(layout.caption, x, y)) {
    return WindowHit::Client;
  }
  const std::uint32_t count =
      (layout.controlCount < kMaxCaptionControls)
          ? layout.controlCount
          : static_cast<std::uint32_t>(kMaxCaptionControls);
  for (std::uint32_t i = 0U; i < count; ++i) {
    if (inside(layout.controls[i], x, y)) {
      return WindowHit::Client;
    }
  }
  return WindowHit::Caption;
}

bool platform_set_custom_frame(bool enabled) noexcept {
  if ((g_window == nullptr) || platform_detail::g_headless) {
    log_message(LogLevel::Warning, "platform",
                "no window to draw the frame of; the frame is unchanged");
    return false;
  }
  if (enabled == g_customFrame) {
    return true;
  }
  if (!enabled) {
    if (!restore_system_frame()) {
      platform_detail::log_sdl_error("could not give the window frame back");
      return false;
    }
    g_customFrame = false;
    return true;
  }
  if (!SDL_SetWindowHitTest(g_window, &hit_test, nullptr)) {
    platform_detail::log_sdl_error(
        "this platform will not hit-test the window; keeping its frame");
    return false;
  }
  if (!SDL_SetWindowBordered(g_window, false)) {
    platform_detail::log_sdl_error(
        "could not take the window's frame off; keeping it");
    static_cast<void>(SDL_SetWindowHitTest(g_window, nullptr, nullptr));
    return false;
  }
  g_customFrame = true;
  return true;
}

bool platform_custom_frame() noexcept {
  return (g_window != nullptr) && g_customFrame;
}

void platform_set_window_frame_layout(
    const WindowFrameLayout &layout) noexcept {
  g_layout = layout;
  if (g_layout.controlCount > kMaxCaptionControls) {
    g_layout.controlCount = static_cast<std::uint32_t>(kMaxCaptionControls);
  }
}

bool platform_window_command(WindowCommand command) noexcept {
  if (g_window == nullptr) {
    log_message(LogLevel::Warning, "platform",
                "no window to minimize, maximize or close");
    return false;
  }
  bool done = false;
  switch (command) {
  case WindowCommand::Minimize:
    done = SDL_MinimizeWindow(g_window);
    break;
  case WindowCommand::ToggleMaximize:
    done = window_maximized(g_window) ? SDL_RestoreWindow(g_window)
                                      : SDL_MaximizeWindow(g_window);
    break;
  case WindowCommand::Close: {
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    quit.common.timestamp = SDL_GetTicksNS();
    done = SDL_PushEvent(&quit);
    break;
  }
  }
  if (!done) {
    platform_detail::log_sdl_error("the window refused the command");
  }
  return done;
}

bool platform_window_maximized() noexcept {
  return (g_window != nullptr) && window_maximized(g_window);
}

void platform_detail::reset_window_frame_state() noexcept {
  g_customFrame = false;
  g_layout = WindowFrameLayout{};
}

} // namespace engine::core

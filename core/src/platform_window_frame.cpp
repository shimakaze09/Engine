// Implements the app-drawn window frame declared in
// platform_window_frame.h on SDL: SDL_SetWindowBordered drops the OS
// frame (on Windows SDL keeps the caption and thick-frame styles and only
// gives the client area the whole window, so snapping, the minimize and
// maximize animations and the taskbar's menu still work),
// SDL_SetWindowHitTest asks classify_window_hit where each press lands,
// and attach_native_frame adds what a native frame does that SDL's
// borderless window leaves out. The title bar's right-click menu and, on
// X11, its double-click are handled here from the polled events.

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

/// What the hit test found last and where, in window units: on X11 a press
/// acts on the result the last motion found, so a caption press is
/// recognized by it.
WindowHit g_lastHit = WindowHit::Client;
float g_lastHitX = 0.0F;
float g_lastHitY = 0.0F;

/// The last caption press X11's window manager took for a drag, the first
/// half of a double-click until the second arrives.
CaptionPress g_lastCaptionPress{};

/// True while SDL runs on X11, the one driver whose title-bar drag swallows
/// the presses a double-click is made of and reports each one.
bool g_x11 = false;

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
  case WindowHit::MaximizeButton:
  case WindowHit::Client:
    break;
  }
  return SDL_HITTEST_NORMAL;
}

bool window_maximized(SDL_Window *window) noexcept {
  return (SDL_GetWindowFlags(window) &
          (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)) != 0U;
}

/// The window's hit area now; false when its size cannot be read.
bool hit_area(SDL_Window *window, WindowHitArea *area) noexcept {
  int width = 0;
  int height = 0;
  if (!SDL_GetWindowSize(window, &width, &height)) {
    return false;
  }
  const float scale = SDL_GetWindowDisplayScale(window);
  area->width = static_cast<float>(width);
  area->height = static_cast<float>(height);
  area->border = kResizeBorder * ((scale > 0.0F) ? scale : 1.0F);
  area->maximized = window_maximized(window);
  return true;
}

SDL_HitTestResult SDLCALL hit_test(SDL_Window *window, const SDL_Point *point,
                                   void *) noexcept {
  WindowHitArea area{};
  if ((point == nullptr) || !hit_area(window, &area)) {
    g_lastHit = WindowHit::Client;
    return SDL_HITTEST_NORMAL;
  }
  g_lastHitX = static_cast<float>(point->x);
  g_lastHitY = static_cast<float>(point->y);
  g_lastHit = classify_window_hit(g_lastHitX, g_lastHitY, area, g_layout);
  return to_sdl(g_lastHit);
}

/// Opens the window menu where a right-click let go on the caption.
void open_window_menu(const SDL_MouseButtonEvent &button) noexcept {
  WindowHitArea area{};
  if ((button.button != SDL_BUTTON_RIGHT) || !hit_area(g_window, &area) ||
      (classify_window_hit(button.x, button.y, area, g_layout) !=
       WindowHit::Caption)) {
    return;
  }
  if (!SDL_ShowWindowSystemMenu(g_window, static_cast<int>(button.x),
                                static_cast<int>(button.y))) {
    platform_detail::log_sdl_error("the window menu could not open");
  }
}

/// On X11, maximizes or restores the window on the second of two caption
/// presses the window manager took for drags.
void take_caption_press(const SDL_CommonEvent &event) noexcept {
  if (!g_x11 || (g_lastHit != WindowHit::Caption)) {
    return;
  }
  const CaptionPress press{event.timestamp, g_lastHitX, g_lastHitY, true};
  if (caption_double_click(g_lastCaptionPress, press, kCaptionDoubleClickNs,
                           kCaptionDoubleClickSlop)) {
    g_lastCaptionPress = CaptionPress{};
    static_cast<void>(platform_window_command(WindowCommand::ToggleMaximize));
    return;
  }
  g_lastCaptionPress = press;
}

/// The window's HWND on Windows; null elsewhere.
void *native_handle() noexcept {
  return SDL_GetPointerProperty(SDL_GetWindowProperties(g_window),
                                SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
}

/// Gives the frame back to the OS; every step is attempted so no part is
/// left behind.
bool restore_system_frame() noexcept {
  platform_detail::detach_native_frame(native_handle());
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
  if (inside(layout.maximizeButton, x, y)) {
    return WindowHit::MaximizeButton;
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

ScreenRect maximized_window_bounds(const ScreenRect &work,
                                   const ScreenRect &monitor,
                                   const HiddenBarEdges &hidden) noexcept {
  // Windows' own frame leaves the same two pixels to an auto-hidden
  // taskbar; one is too few for some mice to reach it reliably.
  constexpr int kHiddenBarGap = 2;
  ScreenRect bounds = work;
  if (hidden.left && (bounds.left <= monitor.left)) {
    bounds.left = monitor.left + kHiddenBarGap;
  }
  if (hidden.top && (bounds.top <= monitor.top)) {
    bounds.top = monitor.top + kHiddenBarGap;
  }
  if (hidden.right && (bounds.right >= monitor.right)) {
    bounds.right = monitor.right - kHiddenBarGap;
  }
  if (hidden.bottom && (bounds.bottom >= monitor.bottom)) {
    bounds.bottom = monitor.bottom - kHiddenBarGap;
  }
  return bounds;
}

bool caption_double_click(const CaptionPress &previous,
                          const CaptionPress &press, std::uint64_t intervalNs,
                          float slop) noexcept {
  if (!previous.valid || !press.valid || (press.timeNs < previous.timeNs) ||
      ((press.timeNs - previous.timeNs) > intervalNs)) {
    return false;
  }
  const float dx = press.x - previous.x;
  const float dy = press.y - previous.y;
  return (dx <= slop) && (dx >= -slop) && (dy <= slop) && (dy >= -slop);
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
  // Without what the OS adds, the frame would not behave as a native one
  // (on Windows a maximized window would cover the taskbar), so the
  // system's frame stays instead.
  if (!platform_detail::attach_native_frame(native_handle())) {
    static_cast<void>(restore_system_frame());
    return false;
  }
  const char *driver = SDL_GetCurrentVideoDriver();
  g_x11 = (driver != nullptr) && (SDL_strcmp(driver, "x11") == 0);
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

CaptionButtonState platform_window_maximize_button() noexcept {
  CaptionButtonState state{};
  if (platform_custom_frame()) {
    platform_detail::native_maximize_button(&state.hovered, &state.pressed);
  }
  return state;
}

void platform_detail::window_frame_event(const SDL_Event &event) noexcept {
  if (!platform_custom_frame()) {
    return;
  }
  if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
    open_window_menu(event.button);
  } else if (event.type == SDL_EVENT_WINDOW_HIT_TEST) {
    take_caption_press(event.common);
  }
}

bool platform_detail::hit_maximize_button() noexcept {
  return g_lastHit == WindowHit::MaximizeButton;
}

void platform_detail::reset_window_frame_state() noexcept {
  g_customFrame = false;
  g_layout = WindowFrameLayout{};
  g_lastHit = WindowHit::Client;
  g_lastCaptionPress = CaptionPress{};
  g_x11 = false;
}

} // namespace engine::core

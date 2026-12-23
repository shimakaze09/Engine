// Implements the per-OS half of the app-drawn frame on Windows: what a
// native frame does that SDL's borderless window leaves out, through a
// subclass of the window's procedure that sees each message before SDL:
// - WM_GETMINMAXINFO and WM_WINDOWPOSCHANGING size a maximized window to
//   its monitor's work area (maximized_window_bounds). SDL sizes it to the
//   whole primary screen, and Windows then takes it for a full-screen app
//   and draws it over the taskbar.
// - WM_NCCALCSIZE keeps the client area the whole window when maximized
//   too, where SDL gives a maximized one the work area whatever its size,
//   and leaves a minimized window none, as a native frame does.
// - WM_NCHITTEST names the app's maximize button HTMAXBUTTON, so Windows 11
//   shows its snap layouts on it; that button's presses and hover then
//   arrive as non-client messages, which are tracked here for the app.
// - DWM draws the shadow, and on Windows 11 the rounded corners, a framed
//   window has.
// CMake selects this file for Windows and platform_frame_posix.cpp for
// every other target.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// After windows.h, whose types they use.
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>

#include "engine/core/logging.h"
#include "engine/core/platform_window_frame.h"
#include "platform_internal.h"

namespace engine::core::platform_detail {

namespace {

/// The subclass's id among the window's subclasses: "Face" in ASCII.
constexpr UINT_PTR kFrameSubclassId = 0x46616365U;

/// DWMWA_WINDOW_CORNER_PREFERENCE with DWMWCP_ROUND and DWMWCP_DEFAULT,
/// named here because SDKs older than Windows 11's lack them; Windows 10
/// refuses the attribute and keeps square corners, as its own frames have.
constexpr DWORD kCornerPreferenceAttribute = 33U;
constexpr int kRoundCorners = 2;
constexpr int kDefaultCorners = 0;

/// ABM_GETAUTOHIDEBAREX, which reads one monitor's auto-hidden taskbar,
/// named here for SDKs that target Windows 7.
constexpr DWORD kAutoHideBarOnMonitor = 0x0000000BU;

/// The maximize button as Windows reports it. Main thread, as the
/// window's messages are.
CaptionButtonState g_maximize{};

ScreenRect to_screen(const RECT &rect) noexcept {
  return ScreenRect{static_cast<int>(rect.left), static_cast<int>(rect.top),
                    static_cast<int>(rect.right),
                    static_cast<int>(rect.bottom)};
}

bool hidden_bar_on(const RECT &monitor, UINT edge) noexcept {
  APPBARDATA data{};
  data.cbSize = sizeof(data);
  data.uEdge = edge;
  data.rc = monitor;
  return SHAppBarMessage(kAutoHideBarOnMonitor, &data) != 0U;
}

/// The bounds a maximized window takes on the monitor nearest `around`,
/// and that monitor's rectangle; false when Windows cannot say.
bool maximized_bounds(const RECT &around, RECT *monitorRect,
                      ScreenRect *bounds) noexcept {
  const HMONITOR monitor = MonitorFromRect(&around, MONITOR_DEFAULTTONEAREST);
  MONITORINFO info{};
  info.cbSize = sizeof(info);
  if ((monitor == nullptr) || !GetMonitorInfoW(monitor, &info)) {
    return false;
  }
  HiddenBarEdges hidden{};
  hidden.left = hidden_bar_on(info.rcMonitor, ABE_LEFT);
  hidden.top = hidden_bar_on(info.rcMonitor, ABE_TOP);
  hidden.right = hidden_bar_on(info.rcMonitor, ABE_RIGHT);
  hidden.bottom = hidden_bar_on(info.rcMonitor, ABE_BOTTOM);
  *monitorRect = info.rcMonitor;
  *bounds = maximized_window_bounds(to_screen(info.rcWork),
                                    to_screen(info.rcMonitor), hidden);
  return true;
}

/// True while the window has the thick frame SDL gives a borderless
/// window: in exclusive or desktop full screen it has none, and then the
/// whole monitor is what the author asked for.
bool framed(HWND hwnd) noexcept {
  return (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_THICKFRAME) != 0;
}

/// The maximized size and position Windows asks for, relative to the
/// monitor as MINMAXINFO's are, set to the work area's.
void limit_maximized_size(HWND hwnd, MINMAXINFO *info) noexcept {
  RECT window{};
  RECT monitor{};
  ScreenRect bounds{};
  if (!framed(hwnd) || !GetWindowRect(hwnd, &window) ||
      !maximized_bounds(window, &monitor, &bounds)) {
    return;
  }
  info->ptMaxPosition.x = bounds.left - monitor.left;
  info->ptMaxPosition.y = bounds.top - monitor.top;
  info->ptMaxSize.x = bounds.right - bounds.left;
  info->ptMaxSize.y = bounds.bottom - bounds.top;
}

/// Holds a maximized window to its monitor's bounds whatever moves it:
/// Windows' own MINMAXINFO adjustment for a monitor other than the
/// primary, a DPI change, a move to another monitor.
void hold_maximized_bounds(HWND hwnd, WINDOWPOS *pos) noexcept {
  // A minimized window keeps the maximized style to come back maximized,
  // and must still go where Windows parks it.
  if (!IsZoomed(hwnd) || IsIconic(hwnd) || !framed(hwnd)) {
    return;
  }
  RECT current{};
  if (!GetWindowRect(hwnd, &current)) {
    return;
  }
  RECT proposed = current;
  if ((pos->flags & SWP_NOMOVE) == 0U) {
    proposed.left = pos->x;
    proposed.top = pos->y;
  }
  if ((pos->flags & SWP_NOSIZE) == 0U) {
    proposed.right = proposed.left + pos->cx;
    proposed.bottom = proposed.top + pos->cy;
  }
  RECT monitor{};
  ScreenRect bounds{};
  if (!maximized_bounds(proposed, &monitor, &bounds) ||
      ((proposed.left == bounds.left) && (proposed.top == bounds.top) &&
       (proposed.right == bounds.right) &&
       (proposed.bottom == bounds.bottom))) {
    return;
  }
  pos->x = bounds.left;
  pos->y = bounds.top;
  pos->cx = bounds.right - bounds.left;
  pos->cy = bounds.bottom - bounds.top;
  pos->flags &= ~static_cast<UINT>(SWP_NOMOVE | SWP_NOSIZE);
}

/// The client area of a window without a frame: the whole window, or
/// nothing while minimized. Windows shrinks a minimized window to a title
/// bar's 160 x 28 or so, which must not read as a size the app was given;
/// with no client area SDL answers with the size the window had.
void size_client_area(HWND hwnd, NCCALCSIZE_PARAMS *params) noexcept {
  if (IsIconic(hwnd)) {
    RECT &client = params->rgrc[0];
    client.right = client.left;
    client.bottom = client.top;
  }
}

/// Follows the pointer over the maximize button, asking Windows to say
/// when it leaves the button's non-client area.
void track_maximize_hover(HWND hwnd, bool over) noexcept {
  g_maximize.hovered = over;
  if (!over) {
    g_maximize.pressed = false;
    return;
  }
  TRACKMOUSEEVENT track{};
  track.cbSize = sizeof(track);
  track.dwFlags = TME_LEAVE | TME_NONCLIENT;
  track.hwndTrack = hwnd;
  static_cast<void>(TrackMouseEvent(&track));
}

/// The maximize button's non-client presses: true when the message was
/// the button's and is handled. A press is kept from DefWindowProc, which
/// would track it and draw a classic button over the app's.
bool take_maximize_press(HWND hwnd, UINT message, WPARAM hit) noexcept {
  const bool onButton = hit == static_cast<WPARAM>(HTMAXBUTTON);
  switch (message) {
  case WM_NCLBUTTONDOWN:
  case WM_NCLBUTTONDBLCLK:
    g_maximize.pressed = onButton;
    return onButton;
  case WM_NCLBUTTONUP:
    if (onButton && g_maximize.pressed) {
      static_cast<void>(
          ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE));
    }
    g_maximize.pressed = false;
    return onButton;
  default:
    return false;
  }
}

/// Gives the window a framed window's shadow and, on Windows 11, its
/// rounded corners, or takes them back. The one-pixel margin is what asks
/// DWM for the shadow of a window without a frame; the app paints over it.
void dress(HWND hwnd, bool framedLook) noexcept {
  const MARGINS margins = framedLook ? MARGINS{1, 1, 1, 1} : MARGINS{0, 0, 0, 0};
  static_cast<void>(DwmExtendFrameIntoClientArea(hwnd, &margins));
  const int corners = framedLook ? kRoundCorners : kDefaultCorners;
  static_cast<void>(DwmSetWindowAttribute(hwnd, kCornerPreferenceAttribute,
                                          &corners, sizeof(corners)));
}

/// Applies a frame change at once, a maximized window's bounds included.
void refresh_frame(HWND hwnd) noexcept {
  static_cast<void>(SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE |
                                     SWP_NOZORDER | SWP_NOACTIVATE));
}

LRESULT CALLBACK frame_proc(HWND hwnd, UINT message, WPARAM wParam,
                            LPARAM lParam, UINT_PTR, DWORD_PTR) noexcept {
  switch (message) {
  case WM_GETMINMAXINFO: {
    const LRESULT result = DefSubclassProc(hwnd, message, wParam, lParam);
    limit_maximized_size(hwnd, reinterpret_cast<MINMAXINFO *>(lParam));
    return result;
  }
  case WM_WINDOWPOSCHANGING:
    hold_maximized_bounds(hwnd, reinterpret_cast<WINDOWPOS *>(lParam));
    break;
  case WM_NCCALCSIZE:
    if ((wParam == static_cast<WPARAM>(TRUE)) && framed(hwnd)) {
      size_client_area(hwnd, reinterpret_cast<NCCALCSIZE_PARAMS *>(lParam));
      return 0;
    }
    break;
  case WM_NCHITTEST: {
    const LRESULT hit = DefSubclassProc(hwnd, message, wParam, lParam);
    return ((hit == HTCLIENT) && hit_maximize_button()) ? HTMAXBUTTON : hit;
  }
  case WM_NCMOUSEMOVE:
    track_maximize_hover(hwnd, wParam == static_cast<WPARAM>(HTMAXBUTTON));
    break;
  case WM_NCMOUSELEAVE:
    g_maximize = CaptionButtonState{};
    break;
  case WM_NCLBUTTONDOWN:
  case WM_NCLBUTTONDBLCLK:
  case WM_NCLBUTTONUP:
    if (take_maximize_press(hwnd, message, wParam)) {
      return 0;
    }
    break;
  case WM_NCDESTROY:
    g_maximize = CaptionButtonState{};
    static_cast<void>(
        RemoveWindowSubclass(hwnd, &frame_proc, kFrameSubclassId));
    break;
  default:
    break;
  }
  return DefSubclassProc(hwnd, message, wParam, lParam);
}

} // namespace

bool attach_native_frame(void *nativeWindow) noexcept {
  const HWND hwnd = static_cast<HWND>(nativeWindow);
  if (hwnd == nullptr) {
    log_message(LogLevel::Warning, "platform",
                "the window has no HWND to give a native frame's behavior");
    return false;
  }
  if (!SetWindowSubclass(hwnd, &frame_proc, kFrameSubclassId, 0U)) {
    log_message(LogLevel::Warning, "platform",
                "Windows refused the window frame's subclass");
    return false;
  }
  dress(hwnd, true);
  refresh_frame(hwnd);
  return true;
}

void detach_native_frame(void *nativeWindow) noexcept {
  const HWND hwnd = static_cast<HWND>(nativeWindow);
  if (hwnd == nullptr) {
    return;
  }
  static_cast<void>(RemoveWindowSubclass(hwnd, &frame_proc, kFrameSubclassId));
  g_maximize = CaptionButtonState{};
  dress(hwnd, false);
  refresh_frame(hwnd);
}

void native_maximize_button(bool *hovered, bool *pressed) noexcept {
  *hovered = g_maximize.hovered;
  *pressed = g_maximize.pressed;
}

} // namespace engine::core::platform_detail

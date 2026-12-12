// Implements the per-OS half of the app-drawn frame for every OS but
// Windows. X11's and Wayland's window managers size a maximized window to
// the work area, keep panels shown and draw the shadow whatever the
// window's decorations, so a borderless window lacks nothing here that the
// OS adds; the title bar's window menu and X11's double-click are handled
// in platform_window_frame.cpp, where SDL's events arrive.

#include "platform_internal.h"

namespace engine::core::platform_detail {

bool attach_native_frame(void *) noexcept { return true; }

void detach_native_frame(void *) noexcept {}

void native_maximize_button(bool *hovered, bool *pressed) noexcept {
  *hovered = false;
  *pressed = false;
}

} // namespace engine::core::platform_detail

// The splash a run opens behind (platform_begin_splash in
// engine/core/platform.h): the one window, shown small and borderless while
// a project loads, from the first frame drawn on it, as Unity's and
// Unreal's editors show a splash before their main window, then hidden and
// given back its size and frame for the main window to be revealed. Whether the
// window is a splash, and the size, border and resizing it gives back, are kept
// on the window itself, in its SDL properties, so they end with it.

#include "engine/core/platform.h"
#include "engine/core/platform_window_frame.h"

#include "platform_internal.h"

#include <SDL3/SDL.h>

namespace engine::core {

namespace {

using platform_detail::g_headless;
using platform_detail::g_window;
using platform_detail::log_sdl_error;

constexpr const char *kSplashProperty = "engine.splash";
constexpr const char *kWidthProperty = "engine.splash.width";
constexpr const char *kHeightProperty = "engine.splash.height";
constexpr const char *kBorderedProperty = "engine.splash.bordered";
constexpr const char *kResizableProperty = "engine.splash.resizable";

/// `side` in window units, from the display's own scale: on a platform
/// whose window units are pixels (Windows, X11) a 200 % display would
/// otherwise show the splash at half its size, as the window's own
/// creation does (platform.cpp).
int scaled(int side) noexcept {
  const float displayScale = SDL_GetWindowDisplayScale(g_window);
  const float pixelDensity = SDL_GetWindowPixelDensity(g_window);
  if ((displayScale <= 0.0F) || (pixelDensity <= 0.0F)) {
    return side;
  }
  const float factor = displayScale / pixelDensity;
  return (factor > 1.01F) ? static_cast<int>(static_cast<float>(side) * factor)
                          : side;
}

/// Records on the window what the splash gives back when it ends.
bool record_main_window(SDL_PropertiesID properties) noexcept {
  const SDL_WindowFlags flags = SDL_GetWindowFlags(g_window);
  WindowGeometry geometry{};
  return (properties != 0U) && platform_window_geometry(&geometry) &&
         SDL_SetNumberProperty(properties, kWidthProperty, geometry.width) &&
         SDL_SetNumberProperty(properties, kHeightProperty, geometry.height) &&
         SDL_SetBooleanProperty(properties, kBorderedProperty,
                                (flags & SDL_WINDOW_BORDERLESS) == 0U) &&
         SDL_SetBooleanProperty(properties, kResizableProperty,
                                (flags & SDL_WINDOW_RESIZABLE) != 0U);
}

/// Shapes the window as the splash: borderless, fixed, centred. Its first
/// frame shows it.
void shape_as_splash(int width, int height) noexcept {
  if (!SDL_SetWindowBordered(g_window, false) ||
      !SDL_SetWindowResizable(g_window, false) ||
      !SDL_SetWindowSize(g_window, scaled(width), scaled(height))) {
    log_sdl_error("failed to shape the splash");
  }
  static_cast<void>(SDL_SetWindowPosition(g_window, SDL_WINDOWPOS_CENTERED,
                                          SDL_WINDOWPOS_CENTERED));
  // X11 and Wayland apply a resize asynchronously; the splash's first
  // frame must already find its own size.
  static_cast<void>(SDL_SyncWindow(g_window));
}

} // namespace

bool platform_begin_splash(int width, int height) noexcept {
  if ((g_window == nullptr) || (width <= 0) || (height <= 0) ||
      platform_window_revealed() || platform_splash_shown()) {
    return false;
  }
  const SDL_PropertiesID properties = SDL_GetWindowProperties(g_window);
  if (!record_main_window(properties) ||
      !SDL_SetBooleanProperty(properties, kSplashProperty, true)) {
    log_sdl_error("failed to record the splash");
    return false;
  }
  if (!g_headless) {
    shape_as_splash(width, height);
  }
  return true;
}

bool platform_splash_shown() noexcept {
  return (g_window != nullptr) &&
         SDL_GetBooleanProperty(SDL_GetWindowProperties(g_window),
                                kSplashProperty, false);
}

void platform_end_splash() noexcept {
  if (!platform_splash_shown()) {
    return;
  }
  const SDL_PropertiesID properties = SDL_GetWindowProperties(g_window);
  static_cast<void>(
      SDL_SetBooleanProperty(properties, kSplashProperty, false));
  if (g_headless) {
    return;
  }
  // An app that took the frame over behind the splash, as the editor's
  // first frame does, keeps it: with the system's back on, SDL would add
  // that frame to every size the window is given.
  const bool bordered =
      !platform_custom_frame() &&
      SDL_GetBooleanProperty(properties, kBorderedProperty, true);
  if (!SDL_HideWindow(g_window) || !SDL_SetWindowBordered(g_window, bordered) ||
      !SDL_SetWindowResizable(
          g_window,
          SDL_GetBooleanProperty(properties, kResizableProperty, true))) {
    log_sdl_error("failed to end the splash");
  }
  // The splash's size reached the queue as resize events; read after the
  // main window has its own back, they would read as its size.
  SDL_PumpEvents();
  SDL_FlushEvent(SDL_EVENT_WINDOW_RESIZED);
  SDL_FlushEvent(SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED);
  SDL_FlushEvent(SDL_EVENT_WINDOW_MOVED);
  WindowGeometry geometry{};
  geometry.width =
      static_cast<int>(SDL_GetNumberProperty(properties, kWidthProperty, 0));
  geometry.height =
      static_cast<int>(SDL_GetNumberProperty(properties, kHeightProperty, 0));
  static_cast<void>(platform_apply_window_geometry(geometry));
}

namespace platform_detail {

void show_drawn_splash() noexcept {
  if (g_headless ||
      ((SDL_GetWindowFlags(g_window) & SDL_WINDOW_HIDDEN) == 0U)) {
    return;
  }
  if (!SDL_ShowWindow(g_window)) {
    log_sdl_error("failed to show the splash");
  }
}

} // namespace platform_detail

} // namespace engine::core

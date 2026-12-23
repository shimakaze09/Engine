// Gives the window the engine's icon (engine/core/app_icon.h) on Linux,
// whose window systems ask the program for one: X11 reads it from a window
// property and Wayland through a protocol of its own, both of which
// SDL_SetWindowIcon speaks. Windows and macOS show the icon the executable
// or its bundle carries, which holds every size.

#include "platform_internal.h"

#include "engine/core/app_icon.h"
#include "engine/core/logging.h"

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>

namespace engine::core::platform_detail {

#if defined(ENGINE_PLATFORM_LINUX)
void give_window_icon() noexcept {
  constexpr int kBytesPerPixel = 4;
  // The largest a taskbar or window switcher shows; they scale it down.
  constexpr int kSide = 128;
  constexpr std::size_t kBytes = std::size_t{kBytesPerPixel} * kSide * kSide;
  const std::unique_ptr<std::uint8_t[]> pixels(new (std::nothrow)
                                                   std::uint8_t[kBytes]);
  if ((pixels == nullptr) ||
      !raster_app_icon(kSide, 0.0F, pixels.get(), kBytes)) {
    return;
  }
  SDL_Surface *surface =
      SDL_CreateSurfaceFrom(kSide, kSide, SDL_PIXELFORMAT_RGBA32, pixels.get(),
                            kSide * kBytesPerPixel);
  // SDL keeps its own copy. A refusal is not an error: a Wayland compositor
  // without the icon protocol has no way to take one, and shows the desktop
  // entry's.
  if ((surface == nullptr) || !SDL_SetWindowIcon(g_window, surface)) {
    char message[256] = {};
    std::snprintf(message, sizeof(message),
                  "the window keeps the system's icon: %s", SDL_GetError());
    log_message(LogLevel::Info, "platform", message);
  }
  SDL_DestroySurface(surface);
}
#else
void give_window_icon() noexcept {}
#endif

} // namespace engine::core::platform_detail

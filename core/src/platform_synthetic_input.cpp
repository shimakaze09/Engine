// Implements the platform layer's simulated input (platform.h): the keys,
// text and pointer steps an agent or a test acts with, handed over as the
// events a keyboard and a mouse send, so a menu, a panel or a game reads
// them through the path it reads a person's through.

#include "engine/core/platform.h"
#include "engine/core/platform_event.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include <SDL3/SDL.h>

#include <cmath>
#include <cstddef>
#include <cstring>

#include "engine/core/utf8.h"

#include "platform_internal.h"

namespace engine::core {

namespace {

/// The pointer steps waiting for their frame, oldest at `head`.
struct PointerQueue final {
  PointerStep steps[kMaxPointerSteps] = {};
  std::size_t head = 0U;
  std::size_t count = 0U;
  /// The step at `head` has moved the pointer and acts next.
  bool moved = false;
  /// This drain of the event queue has had its step.
  bool stepTaken = false;
  /// Where the last step left the pointer, in window units, once one has:
  /// what the next motion is measured from.
  bool placed = false;
  float x = 0.0F;
  float y = 0.0F;
};
PointerQueue g_pointer{};

/// The text waiting to be typed. The event that hands it over points at
/// these bytes, so they stay as they are until the next text is queued.
struct TypedText final {
  char utf8[kMaxTypedBytes + 1U] = {};
  bool waiting = false;
};
TypedText g_typed{};

/// `step`'s point in window units, which a display that draws several
/// pixels a unit makes fewer than the frame's pixels.
SDL_FPoint window_point(const PointerStep &step) noexcept {
  const float density = SDL_GetWindowPixelDensity(platform_detail::g_window);
  const float pixelsPerUnit = (density > 0.0F) ? density : 1.0F;
  return {step.x / pixelsPerUnit, step.y / pixelsPerUnit};
}

SDL_Event motion_event(const PointerStep &step) noexcept {
  const SDL_FPoint point = window_point(step);
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_MOTION;
  event.motion.timestamp = SDL_GetTicksNS();
  event.motion.windowID = SDL_GetWindowID(platform_detail::g_window);
  event.motion.x = point.x;
  event.motion.y = point.y;
  event.motion.xrel = g_pointer.placed ? (point.x - g_pointer.x) : 0.0F;
  event.motion.yrel = g_pointer.placed ? (point.y - g_pointer.y) : 0.0F;
  g_pointer.placed = true;
  g_pointer.x = point.x;
  g_pointer.y = point.y;
  return event;
}

SDL_Event wheel_event(const PointerStep &step) noexcept {
  const SDL_FPoint point = window_point(step);
  SDL_Event event{};
  event.type = SDL_EVENT_MOUSE_WHEEL;
  event.wheel.timestamp = SDL_GetTicksNS();
  event.wheel.windowID = SDL_GetWindowID(platform_detail::g_window);
  event.wheel.y = step.wheel;
  event.wheel.mouse_x = point.x;
  event.wheel.mouse_y = point.y;
  return event;
}

SDL_Event button_event(const PointerStep &step) noexcept {
  const SDL_FPoint point = window_point(step);
  const bool down = step.action == PointerAction::ButtonDown;
  SDL_Event event{};
  event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
  event.button.timestamp = SDL_GetTicksNS();
  event.button.windowID = SDL_GetWindowID(platform_detail::g_window);
  // SDL numbers buttons from 1 (SDL_BUTTON_LEFT); the engine from 0.
  event.button.button = static_cast<Uint8>(step.button + 1);
  event.button.down = down;
  event.button.clicks = 1U;
  event.button.x = point.x;
  event.button.y = point.y;
  return event;
}

/// Hands the waiting text over as one event.
SDL_Event text_event() noexcept {
  SDL_Event event{};
  event.type = SDL_EVENT_TEXT_INPUT;
  event.text.timestamp = SDL_GetTicksNS();
  event.text.windowID = SDL_GetWindowID(platform_detail::g_window);
  event.text.text = g_typed.utf8;
  g_typed.waiting = false;
  return event;
}

/// The modifier a held key is, or none.
SDL_Keymod modifier_of(SDL_Scancode scancode) noexcept {
  switch (scancode) {
  case SDL_SCANCODE_LCTRL:
    return SDL_KMOD_LCTRL;
  case SDL_SCANCODE_LSHIFT:
    return SDL_KMOD_LSHIFT;
  case SDL_SCANCODE_LALT:
    return SDL_KMOD_LALT;
  case SDL_SCANCODE_LGUI:
    return SDL_KMOD_LGUI;
  case SDL_SCANCODE_RCTRL:
    return SDL_KMOD_RCTRL;
  case SDL_SCANCODE_RSHIFT:
    return SDL_KMOD_RSHIFT;
  case SDL_SCANCODE_RALT:
    return SDL_KMOD_RALT;
  case SDL_SCANCODE_RGUI:
    return SDL_KMOD_RGUI;
  default:
    return SDL_KMOD_NONE;
  }
}

/// Queues one key's change as the window's own, with the modifiers `held`.
/// It names the key as well as its place: a control reads the first, and
/// the game's input the second.
bool push_window_key(SDL_Scancode scancode, SDL_Keymod held,
                     bool down) noexcept {
  SDL_Event event{};
  event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.timestamp = SDL_GetTicksNS();
  event.key.windowID = SDL_GetWindowID(platform_detail::g_window);
  event.key.scancode = scancode;
  event.key.key = SDL_GetKeyFromScancode(scancode, held, true);
  event.key.mod = held;
  event.key.down = down;
  return SDL_PushEvent(&event);
}

/// Whether `scancode` is a key of the keyboard.
bool is_key(int scancode) noexcept {
  return (scancode > 0) && (scancode < static_cast<int>(SDL_SCANCODE_COUNT));
}

/// Whether the platform can hand `step` over as a mouse's event.
bool step_is_valid(const PointerStep &step) noexcept {
  return std::isfinite(step.x) && std::isfinite(step.y) &&
         std::isfinite(step.wheel) && (step.button >= 0) &&
         (step.button < static_cast<int>(SDL_BUTTON_X2));
}

} // namespace

bool platform_push_key(int scancode, bool down) noexcept {
  if (!is_key(scancode)) {
    return false;
  }
  SDL_Event event{};
  event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.scancode = static_cast<SDL_Scancode>(scancode);
  event.key.down = down;
  return SDL_PushEvent(&event);
}

bool platform_push_pointer(const PointerStep *steps,
                           std::size_t count) noexcept {
  if ((platform_detail::g_window == nullptr) || (steps == nullptr) ||
      (count > (kMaxPointerSteps - g_pointer.count))) {
    return false;
  }
  for (std::size_t i = 0U; i < count; ++i) {
    if (!step_is_valid(steps[i])) {
      return false;
    }
  }
  for (std::size_t i = 0U; i < count; ++i) {
    const std::size_t at =
        (g_pointer.head + g_pointer.count) % kMaxPointerSteps;
    g_pointer.steps[at] = steps[i];
    ++g_pointer.count;
  }
  return true;
}

std::size_t platform_pointer_steps_left() noexcept { return g_pointer.count; }

bool platform_press_keys(const int *scancodes, std::size_t count) noexcept {
  if ((platform_detail::g_window == nullptr) || (scancodes == nullptr) ||
      (count == 0U) || (count > kMaxChordKeys)) {
    return false;
  }
  for (std::size_t i = 0U; i < count; ++i) {
    if (!is_key(scancodes[i])) {
      return false;
    }
  }
  bool ok = true;
  unsigned held = SDL_KMOD_NONE;
  for (std::size_t i = 0U; i < count; ++i) {
    const auto key = static_cast<SDL_Scancode>(scancodes[i]);
    held |= modifier_of(key);
    ok = push_window_key(key, static_cast<SDL_Keymod>(held), true) && ok;
  }
  for (std::size_t i = count; i > 0U; --i) {
    const auto key = static_cast<SDL_Scancode>(scancodes[i - 1U]);
    held &= ~static_cast<unsigned>(modifier_of(key));
    ok = push_window_key(key, static_cast<SDL_Keymod>(held), false) && ok;
  }
  return ok;
}

bool platform_type_text(const char *text) noexcept {
  if ((platform_detail::g_window == nullptr) || g_typed.waiting ||
      !utf8_is_valid(text) || (text[0] == '\0')) {
    return false;
  }
  const std::size_t bytes = std::strlen(text);
  if (bytes > kMaxTypedBytes) {
    return false;
  }
  std::memcpy(g_typed.utf8, text, bytes + 1U);
  g_typed.waiting = true;
  return true;
}

bool platform_detail::next_synthetic_event(SDL_Event *outEvent) noexcept {
  if (g_typed.waiting) {
    *outEvent = text_event();
    return true;
  }
  if (g_pointer.stepTaken || (g_pointer.count == 0U)) {
    g_pointer.stepTaken = false;
    return false;
  }
  const PointerStep &step = g_pointer.steps[g_pointer.head];
  const bool acts = step.action != PointerAction::Move;
  if (!g_pointer.moved) {
    *outEvent = motion_event(step);
    g_pointer.moved = true;
    if (acts) {
      return true;
    }
  } else {
    *outEvent = (step.action == PointerAction::Wheel) ? wheel_event(step)
                                                      : button_event(step);
  }
  g_pointer.moved = false;
  g_pointer.stepTaken = true;
  g_pointer.head = (g_pointer.head + 1U) % kMaxPointerSteps;
  --g_pointer.count;
  return true;
}

void platform_detail::reset_synthetic_input() noexcept {
  g_pointer = PointerQueue{};
  g_typed = TypedText{};
}

} // namespace engine::core

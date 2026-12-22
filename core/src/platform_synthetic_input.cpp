// Implements the platform layer's simulated input (platform.h): the keys
// and pointer steps an agent or a test acts with, handed over as the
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

/// Whether the platform can hand `step` over as a mouse's event.
bool step_is_valid(const PointerStep &step) noexcept {
  return std::isfinite(step.x) && std::isfinite(step.y) &&
         std::isfinite(step.wheel) && (step.button >= 0) &&
         (step.button < static_cast<int>(SDL_BUTTON_X2));
}

} // namespace

bool platform_push_key(int scancode, bool down) noexcept {
  if ((scancode <= 0) || (scancode >= SDL_SCANCODE_COUNT)) {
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

bool platform_detail::next_pointer_event(SDL_Event *outEvent) noexcept {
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
}

} // namespace engine::core

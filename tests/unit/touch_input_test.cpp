// Verifies touch input test behavior for the Engine test suite.

#include <cstdio>
#include <cstring>

#include "engine/core/input.h"
#include "engine/core/platform.h"
#include "engine/core/touch_input.h"
#include "touch_input_test_hooks.h"

#include "../platform_event_from_sdl.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include <SDL3/SDL.h>

using namespace engine::core;

namespace {

// Callback tracking state.
struct TouchCBState {
  int beganCount = 0;
  int movedCount = 0;
  int endedCount = 0;
  float lastX = 0.0F;
  float lastY = 0.0F;
};

/// Converts touch cb into the target representation.
void touch_cb(const TouchEvent &event, void *userData) noexcept {
  auto *state = static_cast<TouchCBState *>(userData);
  switch (event.phase) {
  case TouchPhase::Began:
    ++state->beganCount;
    break;
  case TouchPhase::Moved:
    ++state->movedCount;
    break;
  case TouchPhase::Ended:
    ++state->endedCount;
    break;
  default:
    break;
  }
  state->lastX = event.x;
  state->lastY = event.y;
}

struct GestureCBState {
  int tapCount = 0;
  int swipeCount = 0;
  int pinchCount = 0;
  int rotateCount = 0;
  SwipeDirection lastSwipeDir = SwipeDirection::Right;
  float lastPinchScale = 1.0F;
};

void tap_cb(const GestureEvent &event, void *userData) noexcept {
  auto *state = static_cast<GestureCBState *>(userData);
  if (event.type == GestureType::Tap) {
    ++state->tapCount;
  }
}

void swipe_cb(const GestureEvent &event, void *userData) noexcept {
  auto *state = static_cast<GestureCBState *>(userData);
  if (event.type == GestureType::Swipe) {
    ++state->swipeCount;
    state->lastSwipeDir = event.swipeDir;
  }
}

void pinch_cb(const GestureEvent &event, void *userData) noexcept {
  auto *state = static_cast<GestureCBState *>(userData);
  if (event.type == GestureType::Pinch) {
    ++state->pinchCount;
    state->lastPinchScale = event.pinchScale;
  }
}

bool init_all() noexcept {
  if (!initialize_input()) {
    return false;
  }
  if (!initialize_touch_input()) {
    shutdown_input();
    return false;
  }
  return true;
}

/// Shuts down the owning system for all.
void shutdown_all() noexcept {
  shutdown_touch_input();
  shutdown_input();
}

// Helper to simulate finger events.
void sim_finger_down(SDL_FingerID fingerId, float x, float y) noexcept {
  SDL_Event ev{};
  ev.type = SDL_EVENT_FINGER_DOWN;
  ev.tfinger.fingerID = fingerId;
  ev.tfinger.x = x;
  ev.tfinger.y = y;
  ev.tfinger.pressure = 1.0F;
  input_process_event(engine::tests::from_sdl(ev));
}

void sim_finger_move(SDL_FingerID fingerId, float x, float y, float dx,
                     float dy) noexcept {
  SDL_Event ev{};
  ev.type = SDL_EVENT_FINGER_MOTION;
  ev.tfinger.fingerID = fingerId;
  ev.tfinger.x = x;
  ev.tfinger.y = y;
  ev.tfinger.dx = dx;
  ev.tfinger.dy = dy;
  ev.tfinger.pressure = 1.0F;
  input_process_event(engine::tests::from_sdl(ev));
}

void sim_finger_cancel(SDL_FingerID fingerId, float x, float y) noexcept {
  SDL_Event ev{};
  ev.type = SDL_EVENT_FINGER_CANCELED;
  ev.tfinger.fingerID = fingerId;
  ev.tfinger.x = x;
  ev.tfinger.y = y;
  ev.tfinger.pressure = 0.0F;
  input_process_event(engine::tests::from_sdl(ev));
}

void sim_finger_up(SDL_FingerID fingerId, float x, float y) noexcept {
  SDL_Event ev{};
  ev.type = SDL_EVENT_FINGER_UP;
  ev.tfinger.fingerID = fingerId;
  ev.tfinger.x = x;
  ev.tfinger.y = y;
  ev.tfinger.pressure = 0.0F;
  input_process_event(engine::tests::from_sdl(ev));
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

bool test_touch_lifecycle() noexcept {
  if (!init_all()) {
    return false;
  }

  TouchCBState cbState{};
  register_touch_callback(&touch_cb, &cbState);

  begin_input_frame();
  sim_finger_down(1, 0.5F, 0.5F);
  end_input_frame();

  if (cbState.beganCount != 1) {
    shutdown_all();
    return false;
  }
  if (active_touch_count() != 1U) {
    shutdown_all();
    return false;
  }

  begin_input_frame();
  sim_finger_move(1, 0.6F, 0.6F, 0.1F, 0.1F);
  end_input_frame();

  if (cbState.movedCount != 1) {
    shutdown_all();
    return false;
  }

  begin_input_frame();
  sim_finger_up(1, 0.6F, 0.6F);
  end_input_frame();

  if (cbState.endedCount != 1) {
    shutdown_all();
    return false;
  }
  if (active_touch_count() != 0U) {
    shutdown_all();
    return false;
  }

  shutdown_all();
  return true;
}

bool test_multi_touch() noexcept {
  if (!init_all()) {
    return false;
  }

  begin_input_frame();
  sim_finger_down(1, 0.3F, 0.3F);
  sim_finger_down(2, 0.7F, 0.7F);
  end_input_frame();

  if (active_touch_count() != 2U) {
    shutdown_all();
    return false;
  }

  TouchEvent te{};
  if (!get_active_touch(0U, &te)) {
    shutdown_all();
    return false;
  }
  if (!get_active_touch(1U, &te)) {
    shutdown_all();
    return false;
  }

  // Out of range.
  if (get_active_touch(2U, &te)) {
    shutdown_all();
    return false;
  }

  begin_input_frame();
  sim_finger_up(1, 0.3F, 0.3F);
  end_input_frame();

  if (active_touch_count() != 1U) {
    shutdown_all();
    return false;
  }

  begin_input_frame();
  sim_finger_up(2, 0.7F, 0.7F);
  end_input_frame();

  if (active_touch_count() != 0U) {
    shutdown_all();
    return false;
  }

  shutdown_all();
  return true;
}

bool test_duplicate_finger_down_reuses_touch() noexcept {
  if (!init_all()) {
    return false;
  }

  begin_input_frame();
  sim_finger_down(7, 0.2F, 0.3F);
  sim_finger_down(7, 0.4F, 0.5F);
  end_input_frame();

  if (active_touch_count() != 1U) {
    shutdown_all();
    return false;
  }

  TouchEvent touch{};
  if (!get_active_touch(0U, &touch)) {
    shutdown_all();
    return false;
  }
  if ((touch.touchId != 7) || (touch.x != 0.4F) || (touch.y != 0.5F)) {
    shutdown_all();
    return false;
  }

  begin_input_frame();
  sim_finger_up(7, 0.4F, 0.5F);
  end_input_frame();

  if (active_touch_count() != 0U) {
    shutdown_all();
    return false;
  }

  shutdown_all();
  return true;
}

bool test_tap_gesture() noexcept {
  if (!init_all()) {
    return false;
  }

  GestureCBState gState{};
  register_gesture_callback(GestureType::Tap, &tap_cb, &gState);

  // Quick tap: finger down and up at same position within a few frames.
  begin_input_frame();
  sim_finger_down(1, 0.5F, 0.5F);
  end_input_frame();

  begin_input_frame();
  sim_finger_up(1, 0.5F, 0.5F);
  end_input_frame();

  if (gState.tapCount != 1) {
    shutdown_all();
    return false;
  }

  shutdown_all();
  return true;
}

bool test_swipe_gesture() noexcept {
  if (!init_all()) {
    return false;
  }

  GestureCBState gState{};
  register_gesture_callback(GestureType::Swipe, &swipe_cb, &gState);

  // Swipe right: finger down, move right significantly, finger up.
  begin_input_frame();
  sim_finger_down(1, 0.2F, 0.5F);
  end_input_frame();

  begin_input_frame();
  sim_finger_move(1, 0.4F, 0.5F, 0.2F, 0.0F);
  end_input_frame();

  begin_input_frame();
  sim_finger_up(1, 0.4F, 0.5F);
  end_input_frame();

  if (gState.swipeCount != 1) {
    shutdown_all();
    return false;
  }
  if (gState.lastSwipeDir != SwipeDirection::Right) {
    shutdown_all();
    return false;
  }

  shutdown_all();
  return true;
}

bool test_pinch_gesture() noexcept {
  if (!init_all()) {
    return false;
  }

  GestureCBState gState{};
  register_gesture_callback(GestureType::Pinch, &pinch_cb, &gState);

  // Two fingers start close, then spread apart.
  begin_input_frame();
  sim_finger_down(1, 0.4F, 0.5F);
  sim_finger_down(2, 0.6F, 0.5F);
  end_input_frame();

  begin_input_frame();
  sim_finger_move(1, 0.3F, 0.5F, -0.1F, 0.0F);
  end_input_frame();

  begin_input_frame();
  sim_finger_move(2, 0.7F, 0.5F, 0.1F, 0.0F);
  end_input_frame();

  // At least one pinch event should have fired.
  if (gState.pinchCount < 1) {
    shutdown_all();
    return false;
  }

  begin_input_frame();
  sim_finger_up(1, 0.3F, 0.5F);
  sim_finger_up(2, 0.7F, 0.5F);
  end_input_frame();

  shutdown_all();
  return true;
}

bool test_mouse_emulation() noexcept {
  if (!init_all()) {
    return false;
  }

  set_touch_mouse_emulation(true);
  if (!is_touch_mouse_emulation_enabled()) {
    shutdown_all();
    return false;
  }

  // A finger down should also trigger mouse button down via emulation.
  begin_input_frame();
  sim_finger_down(1, 0.5F, 0.5F);
  end_input_frame();

  // Mouse button 0 (left) should be down, and the press already carries
  // the cursor (#538 item 4): a tap is a press with no motion before it.
  if (!is_mouse_button_down(0)) {
    shutdown_all();
    return false;
  }
  {
    int pressW = 0;
    int pressH = 0;
    render_drawable_size(&pressW, &pressH);
    const MouseState atPress = mouse_state();
    if ((atPress.x != (pressW / 2)) || (atPress.y != (pressH / 2))) {
      shutdown_all();
      return false;
    }
  }

  // The emulated cursor scales by the live drawable size, never a
  // hard-coded resolution (audit M-11); headless render_drawable_size
  // reports the 1280x720 fallback, so a centered touch lands at its center.
  begin_input_frame();
  sim_finger_move(1, 0.5F, 0.5F, 0.0F, 0.0F);
  end_input_frame();
  int surfaceW = 0;
  int surfaceH = 0;
  render_drawable_size(&surfaceW, &surfaceH);
  const MouseState ms = mouse_state();
  if ((ms.x != (surfaceW / 2)) || (ms.y != (surfaceH / 2))) {
    shutdown_all();
    return false;
  }

  begin_input_frame();
  sim_finger_up(1, 0.5F, 0.5F);
  end_input_frame();

  set_touch_mouse_emulation(false);
  shutdown_all();
  return true;
}

// Emulation hands its mouse events to the sink the input system registers,
// rather than calling the input system itself (touch sits below it). With
// another sink in its place, the emulated press reaches that sink and not
// device state; with none, emulation drives no mouse at all.
PlatformEventKind g_sunkKinds[8] = {};
int g_sunkCount = 0;

void record_sunk_event(const PlatformEvent &event) noexcept {
  if (g_sunkCount < 8) {
    g_sunkKinds[g_sunkCount] = event.kind;
  }
  ++g_sunkCount;
}

bool test_mouse_emulation_goes_to_sink() noexcept {
  if (!init_all()) {
    return false;
  }
  g_sunkCount = 0;
  set_touch_mouse_sink(&record_sunk_event);
  set_touch_mouse_emulation(true);

  begin_input_frame();
  sim_finger_down(1, 0.5F, 0.5F);
  end_input_frame();
  const bool pressSunk =
      (g_sunkCount == 1) &&
      (g_sunkKinds[0] == PlatformEventKind::MouseButtonDown);
  const bool stateUntouched = !is_mouse_button_down(0);

  set_touch_mouse_sink(nullptr);
  begin_input_frame();
  sim_finger_up(1, 0.5F, 0.5F);
  end_input_frame();
  const bool nothingWithoutSink = (g_sunkCount == 1) && !is_mouse_button_down(0);

  set_touch_mouse_emulation(false);
  shutdown_all();
  if (!pressSunk) {
    std::printf("    emulated press: %d event(s) sunk\n", g_sunkCount);
  }
  return pressSunk && stateUntouched && nothingWithoutSink;
}

/// Records the phase of every touch event a test receives.
struct CancelProbe final {
  int cancelled = 0;
  int ended = 0;
};
void cancel_probe_cb(const TouchEvent &event, void *userData) noexcept {
  auto *probe = static_cast<CancelProbe *>(userData);
  if (event.phase == TouchPhase::Cancelled) {
    ++probe->cancelled;
  } else if (event.phase == TouchPhase::Ended) {
    ++probe->ended;
  }
}

/// EXPECTATION (#538 item 3): an OS-cancelled finger releases its slot,
/// reaches listeners as Cancelled (not Ended), lifts the emulated button,
/// and leaves room for the next touch.
bool test_finger_cancel_releases_slot() noexcept {
  if (!init_all()) {
    return false;
  }
  set_touch_mouse_emulation(true);
  CancelProbe probe{};
  if (!register_touch_callback(&cancel_probe_cb, &probe)) {
    shutdown_all();
    return false;
  }
  begin_input_frame();
  sim_finger_down(7, 0.5F, 0.5F);
  end_input_frame();
  if ((active_touch_count() != 1U) || !is_mouse_button_down(0)) {
    shutdown_all();
    return false;
  }
  begin_input_frame();
  sim_finger_cancel(7, 0.5F, 0.5F);
  end_input_frame();
  const bool released = (active_touch_count() == 0U);
  const bool buttonUp = !is_mouse_button_down(0);
  const bool sawCancel = (probe.cancelled == 1) && (probe.ended == 0);
  // The slot is reusable.
  begin_input_frame();
  sim_finger_down(7, 0.25F, 0.25F);
  end_input_frame();
  const bool reusable = (active_touch_count() == 1U);
  unregister_touch_callback(&cancel_probe_cb, &probe);
  shutdown_all();
  return released && buttonUp && sawCancel && reusable;
}

bool test_callback_register_unregister() noexcept {
  if (!init_all()) {
    return false;
  }

  TouchCBState cbState{};
  if (!register_touch_callback(&touch_cb, &cbState)) {
    shutdown_all();
    return false;
  }

  if (!unregister_touch_callback(&touch_cb, &cbState)) {
    shutdown_all();
    return false;
  }

  // After unregister, callback should not fire.
  begin_input_frame();
  sim_finger_down(1, 0.5F, 0.5F);
  end_input_frame();

  if (cbState.beganCount != 0) {
    shutdown_all();
    return false;
  }

  begin_input_frame();
  sim_finger_up(1, 0.5F, 0.5F);
  end_input_frame();

  // Null callback should fail.
  if (register_touch_callback(nullptr)) {
    shutdown_all();
    return false;
  }

  shutdown_all();
  return true;
}

bool test_null_edge_cases() noexcept {
  if (!init_all()) {
    return false;
  }

  if (get_active_touch(0U, nullptr)) {
    shutdown_all();
    return false;
  }

  // A null event used to be the edge case here; with a typed event a null
  // one cannot be expressed, so the case that remains is an event with no
  // touch meaning, which must change nothing.
  touch_process_event(engine::core::PlatformEvent{});
  if (get_active_touch(0U, nullptr)) {
    shutdown_all();
    return false;
  }

  shutdown_all();
  return true;
}

} // namespace

/// Runs this executable or test program.
int main() {
  int passed = 0;
  int failed = 0;

  auto run = [&](const char *name, bool (*fn)() noexcept) {
    if (fn()) {
      ++passed;
      std::printf("  PASS  %s\n", name);
    } else {
      ++failed;
      std::printf("  FAIL  %s\n", name);
    }
  };

  std::printf("--- touch_input tests ---\n");
  run("touch_lifecycle", &test_touch_lifecycle);
  run("multi_touch", &test_multi_touch);
  run("duplicate_finger_down_reuses_touch",
      &test_duplicate_finger_down_reuses_touch);
  run("tap_gesture", &test_tap_gesture);
  run("swipe_gesture", &test_swipe_gesture);
  run("pinch_gesture", &test_pinch_gesture);
  run("mouse_emulation", &test_mouse_emulation);
  run("mouse_emulation_goes_to_sink", &test_mouse_emulation_goes_to_sink);
  run("finger_cancel_releases_slot", &test_finger_cancel_releases_slot);
  run("callback_register_unregister", &test_callback_register_unregister);
  run("null_edge_cases", &test_null_edge_cases);

  std::printf("--- %d passed, %d failed ---\n", passed, failed);
  return (failed > 0) ? 1 : 0;
}

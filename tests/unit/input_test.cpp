// Verifies input test behavior for the Engine test suite.

#include <cstdio>
#include <cstring>

#include "engine/core/input.h"
#include "engine/core/touch_input.h"
#include "touch_input_test_hooks.h"

#include "../platform_event_from_sdl.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) && !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include <SDL3/SDL.h>

using namespace engine::core;

namespace {

bool test_init_shutdown() noexcept {
  if (!initialize_input()) {
    return false;
  }
  shutdown_input();
  return true;
}

bool test_key_state_defaults() noexcept {
  if (!initialize_input()) {
    return false;
  }

  if (is_key_down(kKey_A)) {
    shutdown_input();
    return false;
  }
  if (is_key_pressed(kKey_A)) {
    shutdown_input();
    return false;
  }
  if (is_key_released(kKey_A)) {
    shutdown_input();
    return false;
  }

  shutdown_input();
  return true;
}

bool test_mouse_state_defaults() noexcept {
  if (!initialize_input()) {
    return false;
  }

  const MouseState ms = mouse_state();
  if ((ms.x != 0) || (ms.y != 0)) {
    shutdown_input();
    return false;
  }
  if ((ms.deltaX != 0) || (ms.deltaY != 0)) {
    shutdown_input();
    return false;
  }
  if (ms.scrollDelta != 0) {
    shutdown_input();
    return false;
  }
  for (int i = 0; i < 5; ++i) {
    if (ms.buttons[i]) {
      shutdown_input();
      return false;
    }
  }

  shutdown_input();
  return true;
}

/// EXPECTATION (#538): fractional wheel steps from a precise trackpad add
/// up to whole notches instead of truncating to nothing.
bool test_wheel_accumulates_fractions() noexcept {
  if (!initialize_input()) {
    return false;
  }
  SDL_Event ev{};
  ev.type = SDL_EVENT_MOUSE_WHEEL;
  ev.wheel.y = 0.5F;
  begin_input_frame();
  input_process_event(engine::tests::from_sdl(ev));
  input_process_event(engine::tests::from_sdl(ev));
  input_process_event(engine::tests::from_sdl(ev));
  end_input_frame();
  const int notches = mouse_state().scrollDelta;
  shutdown_input();
  return notches == 1;
}

bool test_action_register() noexcept {
  if (!initialize_input()) {
    return false;
  }

  if (!register_action("jump", kKey_Space)) {
    shutdown_input();
    return false;
  }

  // Not down (key is not down).
  if (is_action_down("jump")) {
    shutdown_input();
    return false;
  }
  if (is_action_pressed("jump")) {
    shutdown_input();
    return false;
  }

  // Unknown action.
  if (is_action_down("unknown")) {
    shutdown_input();
    return false;
  }

  if (action_value("jump") != 0.0F) {
    shutdown_input();
    return false;
  }

  shutdown_input();
  return true;
}

bool test_action_overwrite() noexcept {
  if (!initialize_input()) {
    return false;
  }

  if (!register_action("fire", kKey_Space)) {
    shutdown_input();
    return false;
  }
  if (!register_action("fire", kKey_Return)) {
    shutdown_input();
    return false;
  }

  shutdown_input();
  return true;
}

bool test_max_actions() noexcept {
  if (!initialize_input()) {
    return false;
  }

  char name[16] = {};
  for (std::size_t i = 0U; i < kMaxActions; ++i) {
    std::snprintf(name, sizeof(name), "act_%zu", i);
    if (!register_action(name, static_cast<KeyScancode>(i + 4))) {
      shutdown_input();
      return false;
    }
  }

  // One more should fail.
  if (register_action("overflow", kKey_A)) {
    shutdown_input();
    return false;
  }

  shutdown_input();
  return true;
}

bool test_axis_register_and_rebind() noexcept {
  if (!initialize_input()) {
    return false;
  }

  if (!register_axis("move_x", kKey_A, kKey_D)) {
    shutdown_input();
    return false;
  }

  if (!register_axis("move_x", kKey_Left, kKey_Right)) {
    shutdown_input();
    return false;
  }

  if (axis_value("move_x") != 0.0F) {
    shutdown_input();
    return false;
  }

  shutdown_input();
  return true;
}

bool test_axis_value_from_key_events() noexcept {
  if (!initialize_input()) {
    return false;
  }

  if (!register_axis("move_x", kKey_A, kKey_D)) {
    shutdown_input();
    return false;
  }

  SDL_Event ev{};

  begin_input_frame();
  ev.type = SDL_EVENT_KEY_DOWN;
  ev.key.scancode = static_cast<SDL_Scancode>(kKey_D);
  input_process_event(engine::tests::from_sdl(ev));
  end_input_frame();
  if (axis_value("move_x") != 1.0F) {
    shutdown_input();
    return false;
  }

  begin_input_frame();
  ev.type = SDL_EVENT_KEY_UP;
  ev.key.scancode = static_cast<SDL_Scancode>(kKey_D);
  input_process_event(engine::tests::from_sdl(ev));
  ev.type = SDL_EVENT_KEY_DOWN;
  ev.key.scancode = static_cast<SDL_Scancode>(kKey_A);
  input_process_event(engine::tests::from_sdl(ev));
  end_input_frame();
  if (axis_value("move_x") != -1.0F) {
    shutdown_input();
    return false;
  }

  begin_input_frame();
  ev.type = SDL_EVENT_KEY_DOWN;
  ev.key.scancode = static_cast<SDL_Scancode>(kKey_D);
  input_process_event(engine::tests::from_sdl(ev));
  end_input_frame();
  if (axis_value("move_x") != 0.0F) {
    shutdown_input();
    return false;
  }

  shutdown_input();
  return true;
}

bool test_gamepad_axis_deadzone() noexcept {
  if (!initialize_input()) {
    return false;
  }

  SDL_Event ev{};
  ev.type = SDL_EVENT_GAMEPAD_ADDED;
  input_process_event(engine::tests::from_sdl(ev));

  ev.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
  ev.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
  ev.gaxis.value = 4000; // under default deadzone
  input_process_event(engine::tests::from_sdl(ev));
  if (gamepad_axis_value(SDL_GAMEPAD_AXIS_LEFTX, 8000, 0) != 0.0F) {
    shutdown_input();
    return false;
  }

  ev.gaxis.value = 20000;
  input_process_event(engine::tests::from_sdl(ev));
  if (gamepad_axis_value(SDL_GAMEPAD_AXIS_LEFTX, 8000, 0) <= 0.0F) {
    shutdown_input();
    return false;
  }

  shutdown_input();
  return true;
}

bool test_gamepad_button_state() noexcept {
  if (!initialize_input()) {
    return false;
  }

  SDL_Event ev{};
  ev.type = SDL_EVENT_GAMEPAD_ADDED;
  input_process_event(engine::tests::from_sdl(ev));

  ev.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  ev.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
  input_process_event(engine::tests::from_sdl(ev));
  if (!is_gamepad_button_down(SDL_GAMEPAD_BUTTON_SOUTH, 0)) {
    shutdown_input();
    return false;
  }

  ev.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
  ev.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
  input_process_event(engine::tests::from_sdl(ev));
  if (is_gamepad_button_down(SDL_GAMEPAD_BUTTON_SOUTH, 0)) {
    shutdown_input();
    return false;
  }

  shutdown_input();
  return true;
}

/// Two controllers occupy two slots keyed by their instance ids: the
/// second controller's button lands on slot 1, slot 0 stays clean, a late
/// event from a device that was never announced is dropped, removal
/// frees exactly its slot, and the slot table refuses a fifth device.
bool test_gamepad_slots_keyed_by_instance_id() noexcept {
  if (!initialize_input()) {
    return false;
  }

  bool ok = (connected_gamepad_count() == 0) && !is_gamepad_connected(0);

  SDL_Event ev{};
  ev.type = SDL_EVENT_GAMEPAD_ADDED;
  ev.gdevice.which = 7U;
  input_process_event(engine::tests::from_sdl(ev));
  ev.gdevice.which = 9U;
  input_process_event(engine::tests::from_sdl(ev));
  ok = ok && (connected_gamepad_count() == 2) && is_gamepad_connected(0) &&
       is_gamepad_connected(1) && !is_gamepad_connected(2);

  // Button on the second controller only.
  ev.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  ev.gbutton.which = 9U;
  ev.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
  input_process_event(engine::tests::from_sdl(ev));
  // A query that names no controller hears every one.
  ok = ok && is_gamepad_button_down(kGamepadButton_South, 1) &&
       !is_gamepad_button_down(kGamepadButton_South, 0) &&
       any_gamepad_button_down(kGamepadButton_South);

  // Axis on the first controller only.
  ev.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
  ev.gaxis.which = 7U;
  ev.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
  ev.gaxis.value = 20000;
  input_process_event(engine::tests::from_sdl(ev));
  ok = ok && (gamepad_axis_value(kGamepadAxis_LeftX, 8000, 0) > 0.0F) &&
       (gamepad_axis_value(kGamepadAxis_LeftX, 8000, 1) == 0.0F);

  // A device SDL never announced has no slot; its event changes nothing.
  ev.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  ev.gbutton.which = 42U;
  ev.gbutton.button = SDL_GAMEPAD_BUTTON_EAST;
  input_process_event(engine::tests::from_sdl(ev));
  ok = ok && !is_gamepad_button_down(kGamepadButton_East, 0) &&
       !is_gamepad_button_down(kGamepadButton_East, 1) &&
       (connected_gamepad_count() == 2);

  // Removing the first controller frees slot 0 and leaves slot 1 as is.
  ev.type = SDL_EVENT_GAMEPAD_REMOVED;
  ev.gdevice.which = 7U;
  input_process_event(engine::tests::from_sdl(ev));
  ok = ok && !is_gamepad_connected(0) && is_gamepad_connected(1) &&
       (connected_gamepad_count() == 1) &&
       is_gamepad_button_down(kGamepadButton_South, 1) &&
       (gamepad_axis_value(kGamepadAxis_LeftX, 8000, 0) == 0.0F);

  // The freed slot is reused by the next arrival; a re-announced id keeps
  // its slot with fresh state; the table holds kMaxGamepads and refuses
  // one more.
  ev.type = SDL_EVENT_GAMEPAD_ADDED;
  ev.gdevice.which = 11U;
  input_process_event(engine::tests::from_sdl(ev));
  ok = ok && is_gamepad_connected(0) && (connected_gamepad_count() == 2);
  ev.gdevice.which = 9U;
  input_process_event(engine::tests::from_sdl(ev));
  ok = ok && (connected_gamepad_count() == 2) && is_gamepad_connected(1) &&
       !is_gamepad_button_down(kGamepadButton_South, 1);
  ev.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  ev.gbutton.which = 9U;
  ev.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
  input_process_event(engine::tests::from_sdl(ev));
  ev.type = SDL_EVENT_GAMEPAD_ADDED;
  ev.gdevice.which = 13U;
  input_process_event(engine::tests::from_sdl(ev));
  ev.gdevice.which = 15U;
  input_process_event(engine::tests::from_sdl(ev));
  ok = ok && (connected_gamepad_count() == kMaxGamepads);
  ev.gdevice.which = 17U;
  input_process_event(engine::tests::from_sdl(ev));
  ok = ok && (connected_gamepad_count() == kMaxGamepads);
  ev.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
  ev.gbutton.which = 17U;
  ev.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
  input_process_event(engine::tests::from_sdl(ev));
  for (int slot = 0; slot < kMaxGamepads; ++slot) {
    ok = ok && ((slot == 1) ==
                is_gamepad_button_down(kGamepadButton_South, slot));
  }

  // Out-of-range slots are never connected.
  ok = ok && !is_gamepad_connected(-1) && !is_gamepad_connected(kMaxGamepads);

  shutdown_input();
  return ok;
}

bool test_bounds_check() noexcept {
  if (!initialize_input()) {
    return false;
  }

  if (is_key_down(-1)) {
    shutdown_input();
    return false;
  }
  if (is_key_down(999)) {
    shutdown_input();
    return false;
  }
  if (is_key_pressed(-1)) {
    shutdown_input();
    return false;
  }
  if (is_key_released(999)) {
    shutdown_input();
    return false;
  }

  if (is_mouse_button_down(-1)) {
    shutdown_input();
    return false;
  }
  if (is_mouse_button_down(5)) {
    shutdown_input();
    return false;
  }
  if (is_mouse_button_pressed(-1)) {
    shutdown_input();
    return false;
  }

  if (register_action(nullptr, kKey_A)) {
    shutdown_input();
    return false;
  }
  if (is_action_down(nullptr)) {
    shutdown_input();
    return false;
  }

  shutdown_input();
  return true;
}

/// Touch belongs to the general input lifecycle (audit M-11):
/// initialize_input alone must enable touch event processing through
/// input_process_event, and shutdown_input must disable and clear it.
bool test_touch_integrated_lifecycle() noexcept {
  if (!initialize_input()) {
    return false;
  }

  SDL_Event ev{};
  ev.type = SDL_EVENT_FINGER_DOWN;
  ev.tfinger.fingerID = 7;
  ev.tfinger.x = 0.25F;
  ev.tfinger.y = 0.25F;
  ev.tfinger.pressure = 1.0F;
  input_process_event(engine::tests::from_sdl(ev));

  if (active_touch_count() != 1U) {
    shutdown_input();
    return false;
  }

  shutdown_input();
  if (active_touch_count() != 0U) {
    return false;
  }

  input_process_event(engine::tests::from_sdl(ev));
  return active_touch_count() == 0U;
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

  std::printf("--- input tests ---\n");
  run("init_shutdown", &test_init_shutdown);
  run("key_state_defaults", &test_key_state_defaults);
  run("mouse_state_defaults", &test_mouse_state_defaults);
  run("action_register", &test_action_register);
  run("action_overwrite", &test_action_overwrite);
  run("max_actions", &test_max_actions);
  run("axis_register_and_rebind", &test_axis_register_and_rebind);
  run("axis_value_from_key_events", &test_axis_value_from_key_events);
  run("gamepad_axis_deadzone", &test_gamepad_axis_deadzone);
  run("gamepad_button_state", &test_gamepad_button_state);
  run("gamepad_slots_keyed_by_instance_id",
      &test_gamepad_slots_keyed_by_instance_id);
  run("bounds_check", &test_bounds_check);
  run("wheel_accumulates_fractions", &test_wheel_accumulates_fractions);
  run("touch_integrated_lifecycle", &test_touch_integrated_lifecycle);

  std::printf("--- %d passed, %d failed ---\n", passed, failed);
  return (failed > 0) ? 1 : 0;
}

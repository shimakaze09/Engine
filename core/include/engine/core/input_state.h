// Keyboard, mouse and gamepad state: what the platform's events left down,
// the edges each frame and fixed step saw, and the bus events a change
// emits. It sits below the action mapper and touch, which read it, and
// below the input system (input.h), which drives it through each frame.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/input_codes.h"

namespace engine::core {

// ----- Fixed steps ---------------------------------------------------------
// A frame that simulates several fixed steps gives each its own view of the
// input. The pump records every key, mouse and gamepad event with its
// timestamp; the steps split the time since the last steps ran evenly and
// each takes the events that fall in its share. A step's snapshot holds what
// was down when the step ended and what went down or up during it, so a tap
// inside one step is pressed in that step alone, and one held across steps
// is pressed in the first. The last step always ends in the live state, so a
// release the pump saw without an event (focus loss) or one past the record
// capacity is never lost. During a replay the steps read the input log
// instead (input.h, "Recording and replay").
//
// While a step is current, every query in this header, and the action
// mapper's, answers from its snapshot; touch stays per frame. Main thread
// only, like the pump.

/// Readies `stepCount` step snapshots from the events recorded since the
/// last steps ran. With zero steps the events carry over to the next call.
/// `firstTick` is the first step's SimulationClock::tickIndex before it
/// runs (the steps simulated ahead of it); the input log keys each step by
/// it.
void begin_input_steps(std::uint32_t stepCount,
                       std::uint64_t firstTick) noexcept;
/// Makes the next step's snapshot current. False when every step readied
/// by begin_input_steps has been taken.
bool advance_input_step() noexcept;
/// Queries answer from the live, per-frame state again.
void end_input_steps() noexcept;
/// Drops the recorded events and restarts the step snapshots from the live
/// state. For frames that simulate nothing -- stopped or paused play -- so
/// input from then is never replayed into the next step that runs.
void reset_input_steps() noexcept;

// ----- Keyboard ------------------------------------------------------------

bool is_key_down(KeyScancode scancode) noexcept;
/// True in the frame the key went down, even if it came up again before
/// the frame ended. OS auto-repeat is not a press.
bool is_key_pressed(KeyScancode scancode) noexcept;
/// True in the frame the key came up, including a release that followed a
/// press inside the same frame.
bool is_key_released(KeyScancode scancode) noexcept;

// ----- Mouse ---------------------------------------------------------------

struct MouseState final {
  int x = 0;
  int y = 0;
  int deltaX = 0;
  int deltaY = 0;
  int scrollDelta = 0;
  bool buttons[5] = {};
};

/// Current mouse position and button state.
MouseState mouse_state() noexcept;
/// Returns whether is mouse button down.
bool is_mouse_button_down(int button) noexcept;
/// True in the frame the button went down, even if it came up again
/// before the frame ended.
bool is_mouse_button_pressed(int button) noexcept;

// ----- Gamepad ------------------------------------------------------------
// Up to kMaxGamepads controllers are tracked in the order they arrive;
// `gamepad` is that slot index. A slot follows its device's hotplug
// arrival and removal (the platform opens and closes the device behind
// it), and its button and axis state is keyed to that device's instance
// id, so a second controller never aliases the first. Slots are not
// compacted: unplugging the first controller leaves the second in slot 1.
// So a caller that does not care which controller it hears asks the
// any_gamepad_* queries, as Godot's device -1 and Unity's unpaired
// actions read every device; the per-slot queries are for one player's
// own controller.

/// True while a device occupies the slot.
bool is_gamepad_connected(int gamepad) noexcept;
/// Number of slots a device currently occupies.
int connected_gamepad_count() noexcept;
/// Returns whether is gamepad button down.
bool is_gamepad_button_down(int button, int gamepad) noexcept;
/// True in the frame the button went down, even if it came up again
/// before the frame ended.
bool is_gamepad_button_pressed(int button, int gamepad) noexcept;
// Returns normalized axis value in [-1, 1] with deadzone applied.
float gamepad_axis_value(int axis, int deadzone, int gamepad) noexcept;

/// True while any slot holds a controller.
bool any_gamepad_connected() noexcept;
/// True while the button is down on any connected controller.
bool any_gamepad_button_down(int button) noexcept;
/// True when the button went down this frame on any connected controller.
bool any_gamepad_button_pressed(int button) noexcept;
/// The axis value, deadzone applied, of whichever connected controller
/// pushes it furthest from rest (the lower slot on a tie).
float any_gamepad_axis_value(int axis, int deadzone = 8000) noexcept;

// ----- Input Events (for Event Bus subscribers) ----------------------------

struct KeyEvent final {
  KeyScancode scancode = 0;
  bool down = false;
};

/// Mouse move event payload (position + delta).
struct MouseMoveEvent final {
  int x = 0;
  int y = 0;
  int deltaX = 0;
  int deltaY = 0;
};

/// Mouse button event payload.
struct MouseButtonEvent final {
  int button = 0;
  bool down = false;
};

} // namespace engine::core

// Implements the console commands an agent uses the window's pointer with
// (decision 0027): pointer_move, pointer_click, pointer_drag and
// pointer_scroll act at a point of the picture capture takes, through the
// platform's simulated pointer, so a menu, a panel or a game reads them as
// it reads a mouse. Each holds the agent's next call until its steps have
// arrived and the window has drawn its answer.

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/core/platform.h"
#include "engine/core/text_parse.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace engine::runtime {

namespace {

using core::ConsoleArg;
using core::ConsoleCommandSpec;
using core::ConsoleValueType;
using core::PointerAction;
using core::PointerStep;

/// Frames the agent waits after the last step: the UI reads a step in the
/// frame it arrives, and a menu or popup it opens is complete in the one
/// after.
constexpr std::uint32_t kAnswerFrames = 2U;

/// Moves a drag makes on its way, a frame each: a drag that reached its end
/// in one frame would never pass over what lies between, nor give a drop
/// target the frame in which it takes hold.
constexpr int kDragMoves = 8;

/// The largest coordinate a window is asked about, past any display.
constexpr double kMaxPixel = 32768.0;

/// Most clicks one call makes; three select a line of text.
constexpr int kMaxClicks = 3;

std::uint32_t g_answerFramesLeft = 0U;

constexpr ConsoleArg kXArg{
    "x",      ConsoleValueType::Number,
    true,     "Pixels from the left of the picture capture takes",
    true,     0.0,
    kMaxPixel};
constexpr ConsoleArg kYArg{"y",      ConsoleValueType::Number,
                           true,     "Pixels from the top of that picture",
                           true,     0.0,
                           kMaxPixel};

constexpr ConsoleArg kMoveArgs[] = {kXArg, kYArg};
constexpr ConsoleCommandSpec kMoveSpec{
    "pointer_move",
    "Move the pointer to a point of the window, as a mouse does",
    kMoveArgs,
    2U,
    ConsoleValueType::Boolean,
    "True once the move is queued; the next call waits for the window",
    false};

constexpr ConsoleArg kClickArgs[] = {
    kXArg,
    kYArg,
    {"button", ConsoleValueType::String, false,
     "left (the default), right or middle", false, 0.0, 0.0},
    {"count", ConsoleValueType::Integer, false,
     "Clicks in a row: 2 for a double-click", true, 1.0, kMaxClicks},
};
constexpr ConsoleCommandSpec kClickSpec{
    "pointer_click",
    "Click at a point of the window, as a mouse does",
    kClickArgs,
    4U,
    ConsoleValueType::Boolean,
    "True once the click is queued; the next call waits for the window",
    false};

constexpr ConsoleArg kDragArgs[] = {
    kXArg,
    kYArg,
    {"to_x", ConsoleValueType::Number, true,
     "Pixels from the left where the button is let go", true, 0.0, kMaxPixel},
    {"to_y", ConsoleValueType::Number, true,
     "Pixels from the top where the button is let go", true, 0.0, kMaxPixel},
    {"button", ConsoleValueType::String, false,
     "left (the default), right or middle", false, 0.0, 0.0},
};
constexpr ConsoleCommandSpec kDragSpec{
    "pointer_drag",
    "Press at one point of the window, move to another and let go",
    kDragArgs,
    5U,
    ConsoleValueType::Boolean,
    "True once the drag is queued; the next call waits for the window",
    false};

constexpr ConsoleArg kScrollArgs[] = {
    kXArg,
    kYArg,
    {"notches", ConsoleValueType::Number, true,
     "Wheel notches; positive scrolls up", true, -100.0, 100.0},
};
constexpr ConsoleCommandSpec kScrollSpec{
    "pointer_scroll",
    "Turn the mouse wheel over a point of the window",
    kScrollArgs,
    3U,
    ConsoleValueType::Boolean,
    "True once the scroll is queued; the next call waits for the window",
    false};

/// Reads a number the console has checked against its spec already.
float number(const char *token) noexcept {
  float value = 0.0F;
  static_cast<void>(core::parse_float_token(token, &value));
  return value;
}

/// Reads the button's name at `args[index]`, left when it is not given.
/// False when no button has the name.
bool read_button(const char *const *args, int argCount, int index,
                 int *outButton) noexcept {
  constexpr const char *kNames[] = {"left", "middle", "right"};
  if (argCount <= index) {
    *outButton = 0;
    return true;
  }
  for (int button = 0; button < 3; ++button) {
    if (std::strcmp(args[index], kNames[button]) == 0) {
      *outButton = button;
      return true;
    }
  }
  return false;
}

/// Queues `steps` and holds the agent's next call until they are answered,
/// or tells the console `refusal`.
void push(const PointerStep *steps, std::size_t count,
          const char *refusal) noexcept {
  if (!core::platform_push_pointer(steps, count)) {
    core::console_fail(refusal);
    return;
  }
  g_answerFramesLeft = kAnswerFrames;
  core::console_return_boolean(true);
}

void cmd_move(const char *const *args, int, void *) noexcept {
  const PointerStep step{PointerAction::Move, number(args[1]), number(args[2])};
  push(&step, 1U,
       "pointer_move: there is no window, or it has pointer steps "
       "left to take");
}

void cmd_click(const char *const *args, int argCount, void *) noexcept {
  int button = 0;
  if (!read_button(args, argCount, 3, &button)) {
    core::console_fail("pointer_click: the button is left, right or middle");
    return;
  }
  int clicks = 1;
  if (argCount > 4) {
    static_cast<void>(core::parse_int_token(args[4], &clicks));
  }
  const float x = number(args[1]);
  const float y = number(args[2]);
  // The pointer rests on the point a frame before it presses, as a hand's
  // does: a control drawn over another only takes a press it was hovered
  // for.
  PointerStep steps[1 + (2 * kMaxClicks)] = {{PointerAction::Move, x, y}};
  std::size_t count = 1U;
  for (int i = 0; i < clicks; ++i) {
    steps[count++] = {PointerAction::ButtonDown, x, y, button};
    steps[count++] = {PointerAction::ButtonUp, x, y, button};
  }
  push(steps, count,
       "pointer_click: there is no window, or it has pointer "
       "steps left to take");
}

void cmd_drag(const char *const *args, int argCount, void *) noexcept {
  int button = 0;
  if (!read_button(args, argCount, 5, &button)) {
    core::console_fail("pointer_drag: the button is left, right or middle");
    return;
  }
  const float x = number(args[1]);
  const float y = number(args[2]);
  const float toX = number(args[3]);
  const float toY = number(args[4]);
  PointerStep steps[kDragMoves + 3] = {
      {PointerAction::Move, x, y}, {PointerAction::ButtonDown, x, y, button}};
  std::size_t count = 2U;
  for (int i = 1; i <= kDragMoves; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(kDragMoves);
    steps[count++] = {PointerAction::Move, x + ((toX - x) * t),
                      y + ((toY - y) * t)};
  }
  steps[count++] = {PointerAction::ButtonUp, toX, toY, button};
  push(steps, count,
       "pointer_drag: there is no window, or it has pointer "
       "steps left to take");
}

void cmd_scroll(const char *const *args, int, void *) noexcept {
  const PointerStep step{PointerAction::Wheel, number(args[1]), number(args[2]),
                         0, number(args[3])};
  push(&step, 1U,
       "pointer_scroll: there is no window, or it has pointer "
       "steps left to take");
}

} // namespace

bool agent_pointer_pending() noexcept {
  if (core::platform_pointer_steps_left() > 0U) {
    return true;
  }
  if (g_answerFramesLeft == 0U) {
    return false;
  }
  --g_answerFramesLeft;
  return true;
}

void register_agent_pointer_commands() noexcept {
  g_answerFramesLeft = 0U;
  static_cast<void>(core::console_register(kMoveSpec, &cmd_move, nullptr));
  static_cast<void>(core::console_register(kClickSpec, &cmd_click, nullptr));
  static_cast<void>(core::console_register(kDragSpec, &cmd_drag, nullptr));
  static_cast<void>(core::console_register(kScrollSpec, &cmd_scroll, nullptr));
}

} // namespace engine::runtime

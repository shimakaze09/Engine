// Implements the console commands an agent uses the window's keyboard with
// (decision 0027): key_press presses a key or a shortcut and key_type types
// text into the field that has the keyboard, through the platform's
// simulated keyboard, so a dialog, a field or a game reads them as it reads
// a person's. Each holds the agent's next call until the window has drawn
// its answer.

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/core/input.h"
#include "engine/core/platform.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace engine::runtime {

namespace {

using core::ConsoleArg;
using core::ConsoleCommandSpec;
using core::ConsoleValueType;

/// Frames the agent waits after a key or a text: the window reads the press
/// in the first, its release in the second -- ImGui takes one change of a
/// key a frame -- and a popup the press opens is complete in the third.
constexpr std::uint32_t kAnswerFrames = 3U;

std::uint32_t g_answerFramesLeft = 0U;

constexpr ConsoleArg kPressArgs[] = {
    {"keys", ConsoleValueType::Text, true,
     "The key, or the keys of a shortcut, by the name engine.KEY_<name> "
     "uses: ESCAPE, RETURN, LCTRL S",
     false, 0.0, 0.0},
};
constexpr ConsoleCommandSpec kPressSpec{
    "key_press",
    "Press a key or a shortcut in the window and let it go",
    kPressArgs,
    1U,
    ConsoleValueType::Boolean,
    "True once the keys are queued; the next call waits for the window",
    false};

constexpr ConsoleArg kTypeArgs[] = {
    {"text", ConsoleValueType::Text, true,
     "What to type, as it should read in the field", false, 0.0, 0.0},
};
constexpr ConsoleCommandSpec kTypeSpec{
    "key_type",
    "Type text into the field that has the keyboard, as pointer_click "
    "gives it",
    kTypeArgs,
    1U,
    ConsoleValueType::Boolean,
    "True once the text is queued; the next call waits for the window",
    false};

/// Whether `scancode` is a modifier, which a shortcut holds down for its
/// other keys.
bool is_modifier(int scancode) noexcept {
  return (scancode == core::kKey_LCtrl) || (scancode == core::kKey_LShift) ||
         (scancode == core::kKey_LAlt);
}

/// Holds the agent's next call for the window's answer, or tells the
/// console `refusal`.
void answer(bool queued, const char *refusal) noexcept {
  if (!queued) {
    core::console_fail(refusal);
    return;
  }
  g_answerFramesLeft = kAnswerFrames;
  core::console_return_boolean(true);
}

void cmd_press(const char *const *args, int argCount, void *) noexcept {
  bool wanted[core::kMaxKeyCode + 1] = {};
  if (!agent_keys_or_fail("key_press", args, argCount, 1, wanted)) {
    return;
  }
  int keys[core::kMaxChordKeys] = {};
  std::size_t count = 0U;
  for (const bool modifiers : {true, false}) {
    for (int key = 0; key <= core::kMaxKeyCode; ++key) {
      if (!wanted[key] || (is_modifier(key) != modifiers)) {
        continue;
      }
      if (count == core::kMaxChordKeys) {
        core::console_fail("key_press: a shortcut has at most 8 keys");
        return;
      }
      keys[count++] = key;
    }
  }
  answer(core::platform_press_keys(keys, count),
         "key_press: there is no window, or no key was named");
}

void cmd_type(const char *const *args, int argCount, void *) noexcept {
  char text[core::kMaxTypedBytes + 1U] = {};
  answer(core::console_join_args(args, argCount, 1, text, sizeof(text)) &&
             core::platform_type_text(text),
         "key_type: there is no window, or the text is empty, too long or "
         "not UTF-8");
}

} // namespace

bool agent_keyboard_pending() noexcept {
  if (g_answerFramesLeft == 0U) {
    return false;
  }
  --g_answerFramesLeft;
  return true;
}

void register_agent_keyboard_commands() noexcept {
  g_answerFramesLeft = 0U;
  static_cast<void>(core::console_register(kPressSpec, &cmd_press, nullptr));
  static_cast<void>(core::console_register(kTypeSpec, &cmd_type, nullptr));
}

} // namespace engine::runtime

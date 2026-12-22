// The simulated keyboard an agent uses a window with: a shortcut's keys go
// down in order and come up in reverse, each event naming the window, the
// key and the modifiers held with it, which is what the editor's controls
// read a press by; typed text reaches the window whole, once. The console
// commands over it (key_press, key_type) hold the agent's next call until
// the window has had the frames to answer, and refuse what they cannot
// press or type.
//
// Headless: the events go through the real pump and translation, and
// nothing here draws.

#include "engine/core/console.h"
#include "engine/core/cvar.h"
#include "engine/core/platform.h"
#include "engine/core/platform_event.h"

#include "agent_commands.h"

#include "../test_harness.h"

#include <SDL3/SDL.h>

#include <string>
#include <vector>

namespace {

using engine::core::kMaxChordKeys;
using engine::core::kMaxTypedBytes;
using engine::core::platform_press_keys;
using engine::core::platform_type_text;
using engine::core::PlatformEvent;
using engine::core::PlatformEventKind;
using engine::tests::TestContext;

/// One keyboard event as a control reads it.
struct KeyChange final {
  SDL_Scancode scancode = SDL_SCANCODE_UNKNOWN;
  SDL_Keycode key = SDLK_UNKNOWN;
  SDL_Keymod held = SDL_KMOD_NONE;
  bool down = false;
  bool ofWindow = false;
};

/// What one frame's keyboard sent: the keys in order, and each text.
struct KeyboardFrame final {
  std::vector<KeyChange> keys;
  std::vector<std::string> texts;
};

KeyboardFrame next_frame() {
  KeyboardFrame frame;
  int windowCount = 0;
  SDL_Window **windows = SDL_GetWindows(&windowCount);
  const SDL_WindowID window =
      (windowCount > 0) ? SDL_GetWindowID(windows[0]) : 0U;
  SDL_free(windows);
  PlatformEvent event{};
  while (engine::core::platform_poll_event(&event)) {
    const auto &native = *static_cast<const SDL_Event *>(event.native);
    if ((event.kind == PlatformEventKind::KeyDown) ||
        (event.kind == PlatformEventKind::KeyUp)) {
      frame.keys.push_back({native.key.scancode, native.key.key, native.key.mod,
                            native.key.down,
                            (window != 0U) && (native.key.windowID == window)});
    } else if (event.kind == PlatformEventKind::TextInput) {
      frame.texts.emplace_back(native.text.text);
    }
  }
  return frame;
}

bool is_change(const KeyChange &change, SDL_Scancode scancode, SDL_Keycode key,
               SDL_Keymod held, bool down) noexcept {
  return (change.scancode == scancode) && (change.key == key) &&
         (change.held == held) && (change.down == down) && change.ofWindow;
}

/// Runs a console line and returns whether the command succeeded.
bool run(const char *line) noexcept {
  engine::core::ConsoleResult result{};
  return engine::core::console_execute(line, &result) && result.ok;
}

void check_chord(TestContext &t) {
  constexpr int kSave[] = {SDL_SCANCODE_LCTRL, SDL_SCANCODE_S};
  t.check(platform_press_keys(kSave, 2U), "a shortcut is queued");
  const KeyboardFrame frame = next_frame();
  t.check(frame.keys.size() == 4U, "two keys go down and come up");
  if (frame.keys.size() == 4U) {
    t.check(is_change(frame.keys[0], SDL_SCANCODE_LCTRL, SDLK_LCTRL,
                      SDL_KMOD_LCTRL, true) &&
                is_change(frame.keys[1], SDL_SCANCODE_S, SDLK_S, SDL_KMOD_LCTRL,
                          true),
            "the modifier goes down first and is held for the key");
    t.check(is_change(frame.keys[2], SDL_SCANCODE_S, SDLK_S, SDL_KMOD_LCTRL,
                      false) &&
                is_change(frame.keys[3], SDL_SCANCODE_LCTRL, SDLK_LCTRL,
                          SDL_KMOD_NONE, false),
            "and comes up last");
  }
  t.check(next_frame().keys.empty(), "the next frame has no key event");
}

void check_chord_refusals(TestContext &t) {
  constexpr int kNone[] = {0, SDL_SCANCODE_S};
  constexpr int kPast[] = {SDL_SCANCODE_S, SDL_SCANCODE_COUNT};
  t.check(!platform_press_keys(nullptr, 1U), "no keys are refused");
  t.check(!platform_press_keys(kNone, 0U), "so is an empty chord");
  t.check(!platform_press_keys(kNone, 2U), "and a scancode that is no key");
  t.check(!platform_press_keys(kPast, 2U), "and one past the keyboard's");
  int many[kMaxChordKeys + 1U] = {};
  for (int &key : many) {
    key = SDL_SCANCODE_A;
  }
  t.check(!platform_press_keys(many, kMaxChordKeys + 1U),
          "and more keys than a chord holds");
  t.check(next_frame().keys.empty(), "a refused chord queues none of its keys");
}

void check_text(TestContext &t) {
  // "Tree " and the Chinese for tree.
  constexpr const char *kTree = "Tree \xE6\xA0\x91";
  t.check(platform_type_text(kTree), "text is queued");
  t.check(!platform_type_text("again"), "and waits alone");
  KeyboardFrame frame = next_frame();
  t.check((frame.texts.size() == 1U) && (frame.texts[0] == kTree),
          "it arrives whole, in one event");
  t.check(next_frame().texts.empty(), "and once");

  const std::string full(kMaxTypedBytes, 'x');
  t.check(platform_type_text(full.c_str()), "the longest text is taken");
  frame = next_frame();
  t.check((frame.texts.size() == 1U) && (frame.texts[0] == full),
          "and arrives whole");
  const std::string longer(kMaxTypedBytes + 1U, 'x');
  t.check(!platform_type_text(longer.c_str()), "a longer one is refused");
  t.check(!platform_type_text(""), "so is no text");
  t.check(!platform_type_text(nullptr), "and a null");
  t.check(!platform_type_text("\xE6\xA0"), "and bytes that are not UTF-8");
  t.check(next_frame().texts.empty(), "a refused text types nothing");
}

/// Runs frames until the agent's next call would go through, and returns
/// what they had.
KeyboardFrame until_answered(int *frames) {
  KeyboardFrame all;
  *frames = 0;
  while (engine::runtime::agent_keyboard_pending()) {
    const KeyboardFrame frame = next_frame();
    all.keys.insert(all.keys.end(), frame.keys.begin(), frame.keys.end());
    all.texts.insert(all.texts.end(), frame.texts.begin(), frame.texts.end());
    ++*frames;
  }
  return all;
}

void check_commands(TestContext &t) {
  int frames = 0;
  t.check(run("key_press ESCAPE"), "a key is pressed by its name");
  KeyboardFrame answer = until_answered(&frames);
  t.check((answer.keys.size() == 2U) &&
              is_change(answer.keys[0], SDL_SCANCODE_ESCAPE, SDLK_ESCAPE,
                        SDL_KMOD_NONE, true) &&
              is_change(answer.keys[1], SDL_SCANCODE_ESCAPE, SDLK_ESCAPE,
                        SDL_KMOD_NONE, false),
          "and let go");
  t.check(frames == 3, "the next call waits three frames for the answer");

  t.check(run("key_press S LCTRL"), "a shortcut's keys come in any order");
  answer = until_answered(&frames);
  t.check((answer.keys.size() == 4U) &&
              (answer.keys[0].scancode == SDL_SCANCODE_LCTRL),
          "its modifier goes down first all the same");

  t.check(run("key_type Night Market"), "text needs no quotes");
  answer = until_answered(&frames);
  t.check((answer.texts.size() == 1U) && (answer.texts[0] == "Night Market"),
          "and is typed as it reads");
  t.check(run("key_type \"two  spaces\""), "quotes keep its own spacing");
  answer = until_answered(&frames);
  t.check((answer.texts.size() == 1U) && (answer.texts[0] == "two  spaces"),
          "exactly");

  t.check(!run("key_press"), "a press names a key");
  t.check(!run("key_press ANY"), "that exists");
  t.check(!run("key_type"), "and typing needs text");
  t.check(!run("key_press A B C D E F G H I"), "nine keys are too many");
  t.check(!engine::runtime::agent_keyboard_pending(),
          "a refused call holds nothing");
}

} // namespace

/// Runs this executable or test program.
int main() {
  TestContext t;
  constexpr int kKey = SDL_SCANCODE_A;
  t.check(!platform_press_keys(&kKey, 1U), "with no window no key is pressed");
  t.check(!platform_type_text("a"), "and nothing is typed");

  engine::core::PlatformConfig config{};
  config.headless = true;
  config.title = "agent keyboard test";
  if (!engine::core::initialize_platform(config)) {
    t.fail("headless platform");
    return t.finish("agent_keyboard");
  }
  // What showing a window queues is not this test's.
  static_cast<void>(next_frame());
  check_chord(t);
  check_chord_refusals(t);
  check_text(t);

  if (!engine::core::initialize_cvars() ||
      !engine::core::initialize_console()) {
    t.fail("console");
    return t.finish("agent_keyboard");
  }
  engine::runtime::register_agent_commands();
  check_commands(t);
  engine::core::shutdown_console();
  engine::core::shutdown_cvars();

  t.check(platform_type_text("left over"), "text waits at shutdown");
  engine::core::shutdown_platform();
  t.check(engine::core::initialize_platform(config), "a second platform");
  t.check(next_frame().texts.empty(), "does not type what the first left");
  engine::core::shutdown_platform();
  return t.finish("agent_keyboard");
}

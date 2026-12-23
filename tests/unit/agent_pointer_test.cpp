// The simulated pointer an agent uses a window with: the platform hands
// over one queued step each time the event queue is drained, so a press
// and its release reach the engine on frames of their own, and refuses
// steps it cannot hand over whole. The console commands over it
// (pointer_move, pointer_click, pointer_drag, pointer_scroll) queue what a
// hand would do and hold the agent's next call until the window has had
// the frames to answer.
//
// Headless: the events go through the real pump and translation, and
// nothing here draws. The editor's own menus read the same events through
// its ImGui backend.

#include "engine/core/console.h"
#include "engine/core/cvar.h"
#include "engine/core/platform.h"
#include "engine/core/platform_event.h"

#include "agent_commands.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace {

using engine::core::kMaxPointerSteps;
using engine::core::platform_pointer_steps_left;
using engine::core::platform_push_pointer;
using engine::core::PlatformEvent;
using engine::core::PlatformEventKind;
using engine::core::PointerAction;
using engine::core::PointerStep;

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

/// One frame's mouse events, in the order the engine reads them.
std::vector<PlatformEvent> next_frame() {
  std::vector<PlatformEvent> events;
  PlatformEvent event{};
  while (engine::core::platform_poll_event(&event)) {
    if ((event.kind == PlatformEventKind::MouseMove) ||
        (event.kind == PlatformEventKind::MouseButtonDown) ||
        (event.kind == PlatformEventKind::MouseButtonUp) ||
        (event.kind == PlatformEventKind::MouseWheel) ||
        (event.kind == PlatformEventKind::KeyDown)) {
      events.push_back(event);
    }
  }
  return events;
}

bool at(const PlatformEvent &event, PlatformEventKind kind, float x,
        float y) noexcept {
  return (event.kind == kind) && (event.x == x) && (event.y == y);
}

/// Runs a console line and returns whether the command succeeded.
bool run(const char *line) noexcept {
  engine::core::ConsoleResult result{};
  return engine::core::console_execute(line, &result) && result.ok;
}

void check_one_step_a_frame() {
  constexpr PointerStep kClick[] = {
      {PointerAction::Move, 30.0F, 40.0F},
      {PointerAction::ButtonDown, 32.0F, 40.0F, 2},
      {PointerAction::ButtonUp, 32.0F, 40.0F, 2},
      {PointerAction::Wheel, 32.0F, 44.0F, 0, -3.0F},
  };
  CHECK(platform_push_pointer(kClick, 4U), "four steps are queued");
  CHECK(platform_pointer_steps_left() == 4U, "and wait for their frames");

  std::vector<PlatformEvent> events = next_frame();
  CHECK((events.size() == 1U) &&
            at(events[0], PlatformEventKind::MouseMove, 30.0F, 40.0F),
        "the first frame has the move alone");
  CHECK((events[0].deltaX == 0.0F) && (events[0].deltaY == 0.0F),
        "which starts from nowhere, so it reports no motion");

  events = next_frame();
  CHECK((events.size() == 2U) &&
            at(events[0], PlatformEventKind::MouseMove, 32.0F, 40.0F) &&
            at(events[1], PlatformEventKind::MouseButtonDown, 32.0F, 40.0F),
        "the press goes to its point and presses");
  CHECK((events[0].deltaX == 2.0F) && (events[0].deltaY == 0.0F),
        "the motion is measured from the step before");
  CHECK(events[1].mouseButton == 2, "with the button it names");

  events = next_frame();
  CHECK((events.size() == 2U) &&
            at(events[1], PlatformEventKind::MouseButtonUp, 32.0F, 40.0F) &&
            (events[1].mouseButton == 2),
        "the release has a frame of its own");

  events = next_frame();
  CHECK((events.size() == 2U) &&
            (events[1].kind == PlatformEventKind::MouseWheel) &&
            (events[1].wheelY == -3.0F),
        "and so has the wheel");
  CHECK(platform_pointer_steps_left() == 0U, "nothing waits");
  CHECK(next_frame().empty(), "and the next frame has no pointer event");
}

/// The keyboard's events are not held up by the pointer's, and a frame that
/// has them still gets its one step.
void check_beside_other_events() {
  constexpr PointerStep kMoves[] = {{PointerAction::Move, 1.0F, 1.0F},
                                    {PointerAction::Move, 2.0F, 1.0F}};
  CHECK(platform_push_pointer(kMoves, 2U), "two moves are queued");
  CHECK(engine::core::platform_push_key(static_cast<int>(SDL_SCANCODE_A), true),
        "with a key");
  std::vector<PlatformEvent> events = next_frame();
  CHECK((events.size() == 2U) &&
            (events[0].kind == PlatformEventKind::KeyDown) &&
            at(events[1], PlatformEventKind::MouseMove, 1.0F, 1.0F),
        "the key and one move");
  events = next_frame();
  CHECK((events.size() == 1U) &&
            at(events[0], PlatformEventKind::MouseMove, 2.0F, 1.0F),
        "then the other move");
}

void check_refusals() {
  constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
  constexpr float kInfinity = std::numeric_limits<float>::infinity();
  constexpr PointerStep kGood{PointerAction::Move, 5.0F, 5.0F};
  constexpr PointerStep kBad[] = {
      {PointerAction::Move, kNaN, 0.0F},
      {PointerAction::Move, 0.0F, kInfinity},
      {PointerAction::Wheel, 0.0F, 0.0F, 0, kNaN},
      {PointerAction::ButtonDown, 0.0F, 0.0F, -1},
      {PointerAction::ButtonDown, 0.0F, 0.0F, 5},
  };
  for (const PointerStep &bad : kBad) {
    const PointerStep steps[] = {kGood, bad};
    CHECK(!platform_push_pointer(steps, 2U),
          "a step no mouse sends is refused");
    CHECK(platform_pointer_steps_left() == 0U, "with the good one beside it");
  }
  CHECK(!platform_push_pointer(nullptr, 1U), "no steps are refused");

  const std::vector<PointerStep> full(kMaxPointerSteps, kGood);
  CHECK(!platform_push_pointer(full.data(), kMaxPointerSteps + 1U),
        "more than the queue holds is refused");
  CHECK(platform_push_pointer(full.data(), kMaxPointerSteps),
        "a full queue is taken");
  CHECK(!platform_push_pointer(&kGood, 1U), "and has no room for another");
  std::size_t frames = 0U;
  while (platform_pointer_steps_left() > 0U) {
    CHECK(next_frame().size() == 1U, "each waiting step takes a frame");
    ++frames;
  }
  CHECK(frames == kMaxPointerSteps, "every step arrives");
}

/// Runs frames until the agent's next call would go through, and returns
/// the mouse events they had.
std::vector<PlatformEvent> until_answered(int *frames) {
  std::vector<PlatformEvent> events;
  *frames = 0;
  while (engine::runtime::agent_pointer_pending()) {
    for (const PlatformEvent &event : next_frame()) {
      events.push_back(event);
    }
    ++*frames;
  }
  return events;
}

int count_of(const std::vector<PlatformEvent> &events, PlatformEventKind kind) {
  int count = 0;
  for (const PlatformEvent &event : events) {
    count += (event.kind == kind) ? 1 : 0;
  }
  return count;
}

void check_commands() {
  int frames = 0;
  CHECK(run("pointer_click 100 50"), "a click is taken");
  std::vector<PlatformEvent> events = until_answered(&frames);
  CHECK((count_of(events, PlatformEventKind::MouseButtonDown) == 1) &&
            (count_of(events, PlatformEventKind::MouseButtonUp) == 1),
        "a click is one press and one release");
  CHECK((frames == 5), "three steps, then two frames for the answer");
  for (const PlatformEvent &event : events) {
    CHECK((event.x == 100.0F) && (event.y == 50.0F), "all at the point");
    CHECK(event.mouseButton == 0, "with the left button");
  }

  CHECK(run("pointer_click 7 8 right 2"), "a double right-click is taken");
  events = until_answered(&frames);
  CHECK((count_of(events, PlatformEventKind::MouseButtonDown) == 2) &&
            (count_of(events, PlatformEventKind::MouseButtonUp) == 2),
        "two presses");
  CHECK(events[2].mouseButton == 2, "of the right button");

  CHECK(run("pointer_drag 10 10 90 50"), "a drag is taken");
  events = until_answered(&frames);
  CHECK(count_of(events, PlatformEventKind::MouseButtonDown) == 1,
        "a drag presses once");
  CHECK((events.back().kind == PlatformEventKind::MouseButtonUp) &&
            (events.back().x == 90.0F) && (events.back().y == 50.0F),
        "and lets go at its end");
  CHECK(count_of(events, PlatformEventKind::MouseMove) > 4,
        "passing over what lies between");

  CHECK(run("pointer_scroll 10 10 -2"), "a scroll is taken");
  events = until_answered(&frames);
  CHECK((events.back().kind == PlatformEventKind::MouseWheel) &&
            (events.back().wheelY == -2.0F),
        "and turns the wheel");
  CHECK(run("pointer_move 11 12"), "a move is taken");
  events = until_answered(&frames);
  CHECK((events.size() == 1U) &&
            at(events[0], PlatformEventKind::MouseMove, 11.0F, 12.0F),
        "and only moves");

  CHECK(!run("pointer_click 10 10 thumb"), "an unknown button is refused");
  CHECK(!run("pointer_click -1 10"), "a point off the window is refused");
  CHECK(!run("pointer_click 10 10 left 4"), "so are more clicks than three");
  CHECK(!run("pointer_scroll 10 10"), "and a scroll with no notches");
  CHECK(!engine::runtime::agent_pointer_pending(),
        "a refused call holds nothing");
}

} // namespace

/// Runs this executable or test program.
int main() {
  constexpr PointerStep kMove{PointerAction::Move, 1.0F, 1.0F};
  CHECK(!platform_push_pointer(&kMove, 1U), "with no window there is no point");

  engine::core::PlatformConfig config{};
  config.headless = true;
  config.title = "agent pointer test";
  if (!engine::core::initialize_platform(config)) {
    std::fprintf(stderr, "FAIL: headless platform\n");
    return 2;
  }
  // What showing a window queues is not this test's.
  static_cast<void>(next_frame());
  check_one_step_a_frame();
  check_beside_other_events();
  check_refusals();

  if (!engine::core::initialize_cvars() ||
      !engine::core::initialize_console()) {
    std::fprintf(stderr, "FAIL: console\n");
    return 2;
  }
  engine::runtime::register_agent_commands();
  check_commands();
  engine::core::shutdown_console();
  engine::core::shutdown_cvars();

  CHECK(platform_push_pointer(&kMove, 1U), "a step waits at shutdown");
  engine::core::shutdown_platform();
  CHECK(platform_pointer_steps_left() == 0U, "shutdown forgets it");

  if (g_failures != 0) {
    std::fprintf(stderr, "agent_pointer_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("agent_pointer_test: all checks passed\n");
  return 0;
}

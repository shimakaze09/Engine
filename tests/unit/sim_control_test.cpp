// Checks the simulation hold an agent drives a run with (sim_control.h,
// issue #1290), on the frame flags the pipeline hands it:
// - a held playing frame becomes a paused one, and an unheld one plays;
// - each queued step makes one paused frame a single step, then frames
//   are paused again;
// - the editor's Step goes first, without taking a queued step;
// - a frame outside a play session drops the queue, so a step queued for
//   an ended session never runs and never holds an agent's next call;
// - while the run is starting every playing frame is paused and no step
//   runs, though the session is open, and what was asked for then runs on
//   the first frame after it;
// - the queue refuses 0 and a count past its capacity, queuing nothing;
// - publishing no World clears the hold and the queue;
// - every named key has a scancode and the names are unique.

#include "engine/core/key_names.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/sim_control.h"

#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

using namespace engine::runtime;

int g_failures = 0;
int g_editorSteps = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

bool consume_editor_step() noexcept {
  if (g_editorSteps == 0) {
    return false;
  }
  --g_editorSteps;
  return true;
}

struct Frame final {
  bool playing = false;
  bool paused = false;
  bool step = false;
};

/// Resolves one frame whose play state is `playing` / `paused`.
Frame frame(bool playing, bool paused,
            const EditorBridge *bridge = nullptr) noexcept {
  Frame out{playing, paused, false};
  out.step = resolve_frame_hold(&out.playing, &out.paused, bridge);
  return out;
}

/// A playing frame of a run whose first scene does not show yet.
Frame starting_frame(const EditorBridge *bridge = nullptr) noexcept {
  Frame out{true, false, false};
  out.step = resolve_frame_hold(&out.playing, &out.paused, bridge, true);
  return out;
}

void check_hold_and_steps() noexcept {
  publish_simulation(nullptr, 0U);
  Frame f = frame(true, false);
  expect(f.playing && !f.paused && !f.step, "an unheld session plays");

  set_simulation_held(true);
  f = frame(true, false);
  expect(!f.playing && f.paused && !f.step, "a held session is paused");

  expect(queue_simulation_steps(2U), "two steps queue");
  expect(queued_simulation_steps() == 2U, "two steps wait");
  for (int i = 0; i < 2; ++i) {
    f = frame(true, false);
    expect(f.playing && f.paused && f.step, "a queued step runs one step");
  }
  expect(queued_simulation_steps() == 0U, "the queue drained");
  f = frame(true, false);
  expect(!f.playing && f.paused && !f.step, "then frames are paused again");

  EditorBridge bridge{};
  bridge.consume_step_request = &consume_editor_step;
  g_editorSteps = 1;
  expect(queue_simulation_steps(1U), "one step queues");
  f = frame(false, true, &bridge);
  expect(f.step && (g_editorSteps == 0) && (queued_simulation_steps() == 1U),
         "the editor's Step runs first and leaves the queue");
  f = frame(false, true, &bridge);
  expect(f.step && (queued_simulation_steps() == 0U),
         "the queued step runs on the next paused frame");

  set_simulation_held(false);
  expect(queue_simulation_steps(3U) && simulation_held(),
         "queuing a step holds the simulation");
  f = frame(false, false);
  expect(!f.step && !simulation_in_session() &&
             (queued_simulation_steps() == 0U),
         "a frame outside a session drops the queue");
}

void check_starting() noexcept {
  publish_simulation(nullptr, 0U);
  Frame f = starting_frame();
  expect(!f.playing && f.paused && !f.step, "a starting run is paused");
  expect(!simulation_held() && simulation_in_session(),
         "without holding the simulation, inside its session");
  f = frame(true, false);
  expect(f.playing && !f.paused && !f.step, "it plays once it has started");

  EditorBridge bridge{};
  bridge.consume_step_request = &consume_editor_step;
  g_editorSteps = 1;
  expect(queue_simulation_steps(2U), "steps queue while it starts");
  f = starting_frame(&bridge);
  expect(!f.playing && f.paused && !f.step && (g_editorSteps == 1) &&
             (queued_simulation_steps() == 2U),
         "no step runs, and none is lost");
  f = frame(true, false, &bridge);
  expect(f.step && (g_editorSteps == 0), "the first frame after it steps");
  f = frame(true, false, &bridge);
  expect(f.step && (queued_simulation_steps() == 1U),
         "and so does each frame after");
  publish_simulation(nullptr, 0U);
}

void check_queue_bounds() noexcept {
  publish_simulation(nullptr, 0U);
  expect(!queue_simulation_steps(0U), "0 steps is refused");
  expect(queue_simulation_steps(kMaxQueuedSimulationSteps),
         "a full queue's worth is taken");
  expect(!queue_simulation_steps(1U), "one past capacity is refused");
  expect(queued_simulation_steps() == kMaxQueuedSimulationSteps,
         "a refused queue changes nothing");
  publish_simulation(nullptr, 0U);
  expect(!simulation_held() && (queued_simulation_steps() == 0U),
         "the run's end clears the hold and the queue");
}

void check_key_names() noexcept {
  using engine::core::kKeyNames;
  engine::core::KeyScancode scancode = 0;
  expect(engine::core::key_from_name("W", &scancode) &&
             (scancode == engine::core::kKey_W),
         "W names its key");
  expect(engine::core::key_from_name("LSHIFT", &scancode) &&
             (scancode == engine::core::kKey_LShift),
         "LSHIFT names its key");
  scancode = 7;
  expect(!engine::core::key_from_name("w", &scancode) && (scancode == 7),
         "a name is exact and an unknown one changes nothing");
  expect(!engine::core::key_from_name(nullptr, &scancode),
         "a null name is refused");
  for (std::size_t i = 0U; i < std::size(kKeyNames); ++i) {
    for (std::size_t j = i + 1U; j < std::size(kKeyNames); ++j) {
      expect((std::strcmp(kKeyNames[i].name, kKeyNames[j].name) != 0) &&
                 (kKeyNames[i].scancode != kKeyNames[j].scancode),
             "key names and scancodes are unique");
    }
  }
}

} // namespace

int main() {
  check_hold_and_steps();
  check_starting();
  check_queue_bounds();
  check_key_names();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d simulation control check(s) failed\n",
                 g_failures);
    return 1;
  }
  std::printf("simulation control checks passed\n");
  return 0;
}

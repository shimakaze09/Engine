// Lua sees a key and a mapped action go up (#1052): engine.is_key_released
// and engine.is_action_released report each release exactly once, in
// on_fixed_tick at any frame rate and in on_tick, for a tap shorter than a
// step, for a held press let go later, and for a held press the window's
// focus loss lets go. A charge, hold or variable-height jump resolves on
// that edge.
//
// Drives the production pump with native events pushed into the queue, so
// the routing from SDL to the step snapshots and the mapper is covered
// along with the bindings.

#include "../asset_root.h"
#include "../script_host.h"
#include "engine/engine.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/scripting/bindable_api.h"
#include "engine_pipeline_test_hooks.h"

#include <SDL3/SDL.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace {

constexpr const char *kScriptPath = "release_edge_test.lua";

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

/// Counts Space's releases and those of an action mapped to it, per fixed
/// step and per frame, and publishes them with the step count.
bool write_script() noexcept {
  std::ofstream out(kScriptPath, std::ios::trunc);
  out << "local M = {}\n"
         "local n = {0, 0, 0, 0, 0}\n"
         "local function publish()\n"
         "  engine.set_game_state(string.format('%d %d %d %d %d',\n"
         "    n[1], n[2], n[3], n[4], n[5]))\n"
         "end\n"
         "local function count(slot, released)\n"
         "  if released then n[slot] = n[slot] + 1 end\n"
         "end\n"
         "function M.on_begin_play(self)\n"
         "  engine.register_action('release_edge_charge', engine.KEY_SPACE)\n"
         "  if engine.is_action_released('release_edge_unknown') or\n"
         "     engine.is_action_released(nil) then\n"
         "    error('an unknown action released')\n"
         "  end\n"
         "end\n"
         "function M.on_fixed_tick(self, dt)\n"
         "  n[1] = n[1] + 1\n"
         "  count(2, engine.is_key_released(engine.KEY_SPACE))\n"
         "  count(3, engine.is_action_released('release_edge_charge'))\n"
         "  publish()\n"
         "end\n"
         "function M.on_tick(self, dt)\n"
         "  count(4, engine.is_key_released(engine.KEY_SPACE))\n"
         "  count(5, engine.is_action_released('release_edge_charge'))\n"
         "  publish()\n"
         "end\n"
         "return M\n";
  return static_cast<bool>(out);
}

bool push_key(bool down) noexcept {
  SDL_Event event{};
  event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
  event.key.scancode = SDL_SCANCODE_SPACE;
  event.key.down = down;
  return SDL_PushEvent(&event);
}

bool push_focus_lost() noexcept {
  SDL_Event event{};
  event.type = SDL_EVENT_WINDOW_FOCUS_LOST;
  return SDL_PushEvent(&event);
}

/// Steps, then releases seen by on_fixed_tick for the key and the action,
/// then by on_tick for the key and the action.
using Counts = std::array<int, 5>;

Counts read_counts() noexcept {
  Counts counts{-1, -1, -1, -1, -1};
  const char *cursor = engine::scripting::bindable_get_game_state();
  for (int &value : counts) {
    char *end = nullptr;
    const long parsed =
        (cursor != nullptr) ? std::strtol(cursor, &end, 10) : 0L;
    if ((cursor == nullptr) || (end == cursor)) {
      return Counts{-1, -1, -1, -1, -1};
    }
    value = static_cast<int>(parsed);
    cursor = end;
  }
  return counts;
}

/// Every release count equals `expected`.
bool released_times(const Counts &counts, int expected) noexcept {
  return (counts[1] == expected) && (counts[2] == expected) &&
         (counts[3] == expected) && (counts[4] == expected);
}

/// Frames run after each input, enough for a release to land in a later
/// step and a later frame than its press.
constexpr int kSpanFrames = 3;
/// A settle frame, then a span after each of the five inputs below.
constexpr int kFramesPerRun = 1 + (5 * kSpanFrames);

/// Runs `frames` frames.
bool run_frames(engine::EnginePipeline &pipeline, int frames) noexcept {
  bool ok = true;
  for (int frame = 0; frame < frames; ++frame) {
    ok = pipeline.execute_frame() && ok;
  }
  return ok;
}

/// A tap, a hold and a focus loss at `stepsPerFrame` fixed steps a frame;
/// returns the counts after all three.
Counts run(int stepsPerFrame) noexcept {
  engine::EnginePipeline pipeline;
  if (!pipeline.initialize(0U) ||
      (engine::tests::attach_script_host(
           *engine::EnginePipelineTestAccess::world(pipeline), kScriptPath) ==
       engine::runtime::kInvalidEntity)) {
    pipeline.teardown();
    return Counts{-1, -1, -1, -1, -1};
  }
  CHECK(pipeline.set_frame_delta_override(stepsPerFrame / 60.0),
        "delta override");
  CHECK(run_frames(pipeline, 1), "settle frame");

  // Down and up inside one frame's batch: shorter than any step.
  CHECK(push_key(true) && push_key(false), "push a tap");
  CHECK(run_frames(pipeline, kSpanFrames), "frames after the tap");
  CHECK(released_times(read_counts(), 1), "a tap releases once");

  CHECK(push_key(true), "push a hold");
  CHECK(run_frames(pipeline, kSpanFrames), "frames holding");
  CHECK(released_times(read_counts(), 1), "a held key has not released");
  CHECK(push_key(false), "push the hold's release");
  CHECK(run_frames(pipeline, kSpanFrames), "frames after the release");
  CHECK(released_times(read_counts(), 2), "a hold releases once");

  CHECK(push_key(true), "push a hold before losing focus");
  CHECK(run_frames(pipeline, kSpanFrames), "frames holding");
  CHECK(push_focus_lost(), "push the focus loss");
  CHECK(run_frames(pipeline, kSpanFrames), "frames after the focus loss");
  const Counts counts = read_counts();
  CHECK(released_times(counts, 3), "a focus loss releases a held key once");
  pipeline.teardown();
  return counts;
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: could not locate bundled assets\n");
    return 1;
  }
  if (!write_script()) {
    std::fprintf(stderr, "FAIL: write the test script\n");
    return 1;
  }
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.core.workerThreads = 1U;
  if (!engine::bootstrap(config)) {
    std::fprintf(stderr, "FAIL: bootstrap\n");
    std::remove(kScriptPath);
    return 2;
  }

  // The same input at one step a frame and at three must release as often,
  // and every frame must run its steps.
  constexpr int kStepsPerFrame[] = {1, 3};
  for (const int stepsPerFrame : kStepsPerFrame) {
    const Counts counts = run(stepsPerFrame);
    std::printf("%d step(s) a frame: steps %d, fixed-tick releases %d/%d, "
                "on_tick releases %d/%d\n",
                stepsPerFrame, counts[0], counts[1], counts[2], counts[3],
                counts[4]);
    CHECK(counts[0] == kFramesPerRun * stepsPerFrame,
          "every frame ran its steps");
  }

  engine::shutdown();
  std::remove(kScriptPath);

  if (g_failures != 0) {
    std::fprintf(stderr, "release_edge_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("release_edge_test: all checks passed\n");
  return 0;
}

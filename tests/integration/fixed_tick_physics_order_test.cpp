// on_fixed_tick runs between physics steps, never ahead of them (#883). A
// frame that catches up several fixed steps used to run every step's
// on_fixed_tick first and the physics after, so the second and later
// ticks of a frame read the pose from before the frame's first physics
// step. A script steering a body from what it reads then behaved
// differently at 20 frames a second than at 60.
//
// Drives the production pipeline with a Lua script that drops a body
// under gravity and, in each on_fixed_tick, reads its height and vertical
// speed, folds both into a checksum weighted by the tick's number, and
// steers the body with a velocity computed from what it read, as a
// controller does. The same steps run at one, two, three and eight (the
// most a frame catches up) fixed steps per frame must read the same state
// in the same ticks, so the checksums must match exactly.

#include "../asset_root.h"
#include "../script_host.h"
#include "engine/engine.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/scripting/bindable_api.h"
#include "engine_pipeline_test_hooks.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

namespace {

constexpr const char *kScriptPath = "fixed_tick_physics_order_test.lua";

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

/// Drops a cube under gravity in on_begin_play. Every fixed tick adds the
/// height and speed it reads, times the tick's number, to a running sum,
/// so a tick that reads stale state changes the sum, and sets a velocity
/// pulling the body towards a height of 5 from what it read, so a write
/// that lands after the wrong physics step changes every later read.
bool write_script() noexcept {
  std::ofstream out(kScriptPath, std::ios::trunc);
  out << "local M = {}\n"
         "local body, ticks, sum = nil, 0, 0\n"
         "function M.on_begin_play(self)\n"
         "  body = engine.spawn_shape('cube', 0, 10, 0)\n"
         "  if body == nil or not engine.add_rigid_body(body, 1) then\n"
         "    error('could not create the falling body')\n"
         "  end\n"
         "end\n"
         "function M.on_fixed_tick(self, dt)\n"
         "  ticks = ticks + 1\n"
         "  local _, y = engine.get_position(body)\n"
         "  local _, vy = engine.get_velocity(body)\n"
         "  sum = sum + (y + vy) * ticks\n"
         "  engine.set_velocity(body, 0, vy + (5 - y) * dt * 4, 0)\n"
         "  engine.set_game_state(string.format('%d %.9g', ticks, sum))\n"
         "end\n"
         "return M\n";
  return static_cast<bool>(out);
}

/// One run of `totalSteps` fixed steps at `stepsPerFrame` steps a frame;
/// returns the published "ticks sum" text, or "" when a frame failed.
std::string run(int stepsPerFrame, int totalSteps) noexcept {
  engine::EnginePipeline pipeline;
  if (!pipeline.initialize(0U) ||
      (engine::tests::attach_script_host(
           *engine::EnginePipelineTestAccess::world(pipeline), kScriptPath) ==
       engine::runtime::kInvalidEntity)) {
    pipeline.teardown();
    return {};
  }
  CHECK(pipeline.set_frame_delta_override(stepsPerFrame / 60.0),
        "delta override");
  bool framesOk = true;
  for (int steps = 0; steps < totalSteps; steps += stepsPerFrame) {
    framesOk = pipeline.execute_frame() && framesOk;
  }
  CHECK(framesOk, "every frame ran");
  const char *state = engine::scripting::bindable_get_game_state();
  std::string published = (framesOk && (state != nullptr)) ? state : "";
  pipeline.teardown();
  return published;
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

  // 24 steps divide evenly into frames of one, two, three and eight.
  constexpr int kSteps = 24;
  const std::string one = run(1, kSteps);
  std::printf("1 step a frame:  %s\n", one.c_str());
  CHECK(std::strncmp(one.c_str(), "24 ", 3U) == 0,
        "one step a frame ran every tick and published them");
  constexpr int kCatchUpStepsPerFrame[] = {2, 3, 8};
  for (const int stepsPerFrame : kCatchUpStepsPerFrame) {
    const std::string caughtUp = run(stepsPerFrame, kSteps);
    std::printf("%d steps a frame: %s\n", stepsPerFrame, caughtUp.c_str());
    CHECK(caughtUp == one, "catching up read the same state in the same ticks");
  }

  engine::shutdown();
  std::remove(kScriptPath);

  if (g_failures != 0) {
    std::fprintf(stderr, "fixed_tick_physics_order_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::printf("fixed_tick_physics_order_test: all checks passed\n");
  return 0;
}

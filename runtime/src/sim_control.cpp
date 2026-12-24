// Keeps the simulation hold and step queue a driver with no editor uses,
// and applies them to each frame's play flags for the pipeline.

#include "engine/runtime/sim_control.h"

#include "engine/runtime/editor_bridge.h"

namespace engine::runtime {

namespace {

bool g_held = false;
bool g_inSession = false;
std::uint32_t g_queued = 0U;
World *g_world = nullptr;
std::uint64_t g_tick = 0U;

} // namespace

void set_simulation_held(bool held) noexcept { g_held = held; }

bool simulation_held() noexcept { return g_held; }

bool queue_simulation_steps(std::uint32_t count) noexcept {
  if ((count == 0U) || (count > kMaxQueuedSimulationSteps - g_queued)) {
    return false;
  }
  g_held = true;
  g_queued += count;
  return true;
}

std::uint32_t queued_simulation_steps() noexcept { return g_queued; }

bool simulation_in_session() noexcept { return g_inSession; }

World *simulated_world() noexcept { return g_world; }

std::uint64_t simulated_tick() noexcept { return g_tick; }

bool resolve_frame_hold(bool *isPlaying, bool *isPaused,
                        const EditorBridge *bridge, bool starting) noexcept {
  g_inSession = *isPlaying || *isPaused;
  if (!g_inSession) {
    g_queued = 0U; // a step queued for a session that ended never runs
    return false;
  }
  if (*isPlaying && (g_held || starting)) {
    *isPlaying = false;
    *isPaused = true;
  }
  if (!*isPaused || starting) {
    return false;
  }
  // The editor's Step first, so a queued step never swallows the click.
  bool step = (bridge != nullptr) && (bridge->consume_step_request != nullptr) &&
              bridge->consume_step_request();
  if (!step && (g_queued > 0U)) {
    --g_queued;
    step = true;
  }
  *isPlaying = step;
  return step;
}

void publish_simulation(World *world, std::uint64_t tick) noexcept {
  g_world = world;
  g_tick = tick;
  if (world == nullptr) {
    g_held = false;
    g_inSession = false;
    g_queued = 0U;
  }
}

} // namespace engine::runtime

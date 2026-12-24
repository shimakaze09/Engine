// Lets a driver with no editor -- an agent over MCP, a test -- hold the
// simulation and advance it a fixed step at a time, as the editor's Pause
// and Step do (decision 0027). A held session is paused: its frames run
// no step, no gameplay script and no physics, so how long a driver waits
// between calls changes nothing it can observe. Each queued step then
// runs as a frame of exactly one fixed step, whatever the clock says, so
// the same calls reach the same World::state_hash on every run.
//
// The state is the run's, not one World's: it survives a scene change and
// is cleared by the pipeline's teardown. Main thread only.

#pragma once

#include <cstdint>

namespace engine::runtime {

class World;
struct EditorBridge;

/// The most steps that may wait in the queue at once: a little over three
/// hours of simulation at 60 steps a second.
inline constexpr std::uint32_t kMaxQueuedSimulationSteps = 1U << 20U;

/// Holds the simulation (true) or lets it play on the clock again
/// (false). Holding drops nothing: steps already queued still run.
void set_simulation_held(bool held) noexcept;
/// Whether the simulation is held.
bool simulation_held() noexcept;

/// Holds the simulation and queues `count` steps to run, one a frame.
/// False, with nothing queued, for 0 or when the queue would pass
/// kMaxQueuedSimulationSteps.
bool queue_simulation_steps(std::uint32_t count) noexcept;
/// Steps queued and not yet run. A frame outside a play session drops
/// them: they belonged to the session that ended.
std::uint32_t queued_simulation_steps() noexcept;
/// Whether the last frame was in a play session, playing or paused, so a
/// queued step would run.
bool simulation_in_session() noexcept;

/// The World the running pipeline simulates and its tick (fixed steps
/// since the session began), as of the last frame's timing stage. Null
/// outside a run.
World *simulated_world() noexcept;
/// The tick simulated_world() has reached.
std::uint64_t simulated_tick() noexcept;

/// For the pipeline. Applies the hold to one frame's play flags: a held
/// playing frame becomes a paused one, and a paused frame becomes a
/// playing frame of one fixed step when the editor (`bridge`, which may
/// be null) or the queue asks for a step, taking that request. While the
/// run is still `starting`, its first scene not shown yet, a playing frame
/// is paused as well and every request waits. Returns whether this frame is
/// such a single step.
bool resolve_frame_hold(bool *isPlaying, bool *isPaused,
                        const EditorBridge *bridge,
                        bool starting = false) noexcept;
/// For the pipeline: publishes the World and tick simulated_world() and
/// simulated_tick() report; null clears them, and the hold and queue too,
/// at the run's end.
void publish_simulation(World *world, std::uint64_t tick) noexcept;

} // namespace engine::runtime

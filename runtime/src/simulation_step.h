// Runs one fixed step of a World's simulation as a job graph: the
// transform update over every chunk and, with physics on, each chunk's
// physics integration and the collision resolve after them. The pipeline
// calls it once per step, between that step's gameplay and the next's,
// so a script in step N reads what step N-1 simulated. Its job storage is
// sized once for a full-capacity World and reused, so a step allocates
// nothing.

#pragma once

#include "engine/core/job_system.h"
#include "engine/runtime/world.h"

#include <array>
#include <atomic>
#include <cstddef>

namespace engine::runtime {

/// Transforms one update or physics job covers. A chunk is the unit of
/// parallel work: large enough that job overhead stays small next to the
/// per-entity work, small enough to spread a mid-size World over workers.
inline constexpr std::size_t kSimulationChunkSize = 256U;

/// Chunks a full-capacity World splits into.
inline constexpr std::size_t kSimulationStepChunks =
    (World::kMaxEntities + kSimulationChunkSize - 1U) / kSimulationChunkSize;

static_assert((2U * kSimulationStepChunks) + 1U <= core::kMaxJobs,
              "a full-capacity World's step must fit one job graph");

/// The arguments of one job: a chunk's update and physics jobs share one,
/// filled before the graph dispatches and only read by the jobs.
struct SimulationChunkJob final {
  World *world = nullptr;
  std::size_t startIndex = 0U;
  std::size_t count = 0U;
  float deltaSeconds = 0.0F;
  std::atomic<bool> *failed = nullptr;
};

/// Job storage for one fixed step. Owned by the caller, which keeps one
/// for the life of the World it steps; run_simulation_step overwrites it
/// on every call.
struct SimulationStepJobs final {
  std::array<SimulationChunkJob, kSimulationStepChunks> chunks =
      std::array<SimulationChunkJob, kSimulationStepChunks>();
  SimulationChunkJob resolve{};
  std::atomic<bool> failed = false;
};

/// Simulates one fixed step of `deltaSeconds` seconds on the job system and
/// commits it. The World must be in Input; it leaves in Simulation with
/// the step committed, ready for end_update_phase before the next step's
/// gameplay or for begin_transform_phase after the frame's last step.
/// Main thread only, with no other job graph open. False, with the reason
/// logged, when the graph cannot be built or run or a physics job
/// reports failure; the World is then mid-step and the run must stop.
[[nodiscard]] bool run_simulation_step(SimulationStepJobs &jobs, World &world,
                                       bool runPhysics,
                                       float deltaSeconds) noexcept;

} // namespace engine::runtime

// Builds and runs the job graph of one fixed simulation step: an update
// job per transform chunk, and with physics on a physics job per chunk
// after its update and one collision resolve after every physics job.
// The World's phase changes happen here on the main thread, outside the
// graph, so no job ever races a phase transition.

#include "simulation_step.h"

#include "engine/core/logging.h"
#include "engine/runtime/physics_bridge.h"

namespace engine::runtime {
namespace {

void mark_failed(const SimulationChunkJob &job) noexcept {
  if (job.failed != nullptr) {
    job.failed->store(true, std::memory_order_release);
  }
}

void update_chunk_job(void *userData) noexcept {
  const auto *job = static_cast<const SimulationChunkJob *>(userData);
  if (!job->world->update_transforms_range(job->startIndex, job->count,
                                           job->deltaSeconds)) {
    mark_failed(*job);
  }
}

void physics_chunk_job(void *userData) noexcept {
  const auto *job = static_cast<const SimulationChunkJob *>(userData);
  if (!step_physics_range(*job->world, job->startIndex, job->count,
                          job->deltaSeconds)) {
    mark_failed(*job);
  }
}

void resolve_collisions_job(void *userData) noexcept {
  const auto *job = static_cast<const SimulationChunkJob *>(userData);
  if (!resolve_collisions(*job->world, job->deltaSeconds)) {
    mark_failed(*job);
  }
}

core::JobHandle submit(core::JobFunction function,
                       SimulationChunkJob *job) noexcept {
  core::Job submitted{};
  submitted.function = function;
  submitted.data = job;
  return core::submit(submitted);
}

bool link(core::JobHandle prerequisite, core::JobHandle dependent) noexcept {
  return core::is_valid_handle(prerequisite) &&
         core::is_valid_handle(dependent) &&
         core::add_dependency(prerequisite, dependent);
}

/// The step's jobs share its World, delta and failure flag; only the
/// range differs between chunks.
SimulationChunkJob chunk_job(SimulationStepJobs &jobs, World &world,
                             float deltaSeconds, std::size_t startIndex,
                             std::size_t count) noexcept {
  SimulationChunkJob job{};
  job.world = &world;
  job.startIndex = startIndex;
  job.count = count;
  job.deltaSeconds = deltaSeconds;
  job.failed = &jobs.failed;
  return job;
}

/// Submits chunk `chunk`'s update job and, when `resolve` is valid, its
/// physics job between that update and the resolve. A physics chunk
/// integrates the bodies its update just wrote, so it waits on that update
/// alone, never the whole step's.
bool submit_chunk(SimulationStepJobs &jobs, std::size_t chunk,
                  core::JobHandle resolve) noexcept {
  const core::JobHandle update = submit(&update_chunk_job, &jobs.chunks[chunk]);
  if (!core::is_valid_handle(update)) {
    return false;
  }
  if (!core::is_valid_handle(resolve)) {
    return true;
  }
  const core::JobHandle physics =
      submit(&physics_chunk_job, &jobs.chunks[chunk]);
  return link(update, physics) && link(physics, resolve);
}

/// Fills and submits every job of the step. The resolve is submitted
/// first, with no chunk to wait on yet, so each physics job can be linked
/// to it as it is submitted; with no transforms it runs on its own.
bool submit_step_jobs(SimulationStepJobs &jobs, World &world, bool runPhysics,
                      float deltaSeconds) noexcept {
  core::JobHandle resolve{};
  if (runPhysics) {
    jobs.resolve = chunk_job(jobs, world, deltaSeconds, 0U, 0U);
    resolve = submit(&resolve_collisions_job, &jobs.resolve);
    if (!core::is_valid_handle(resolve)) {
      return false;
    }
  }
  const std::size_t transformCount = world.transform_count();
  std::size_t chunk = 0U;
  for (std::size_t start = 0U; start < transformCount;
       start += kSimulationChunkSize, ++chunk) {
    const std::size_t remaining = transformCount - start;
    const std::size_t count =
        (remaining < kSimulationChunkSize) ? remaining : kSimulationChunkSize;
    jobs.chunks[chunk] = chunk_job(jobs, world, deltaSeconds, start, count);
    if (!submit_chunk(jobs, chunk, resolve)) {
      return false;
    }
  }
  return true;
}

/// Drains and closes the graph, reporting whether every job ran and
/// succeeded.
bool finish_step_graph(const SimulationStepJobs &jobs) noexcept {
  // end_frame_graph needs the whole graph drained, not one handle.
  core::wait_all();
  if (!core::end_frame_graph()) {
    core::log_message(core::LogLevel::Error, "engine",
                      "failed to end frame graph");
    return false;
  }
  if (jobs.failed.load(std::memory_order_acquire)) {
    core::log_message(core::LogLevel::Error, "engine",
                      "frame graph job execution failed");
    return false;
  }
  return true;
}

} // namespace

bool run_simulation_step(SimulationStepJobs &jobs, World &world,
                         bool runPhysics, float deltaSeconds) noexcept {
  world.begin_update_phase();
  if (world.current_phase() != WorldPhase::Simulation) {
    return false;
  }
  if (!core::begin_frame_graph()) {
    core::log_message(core::LogLevel::Error, "engine",
                      "failed to begin frame graph");
    return false;
  }
  jobs.failed.store(false, std::memory_order_release);
  if (!submit_step_jobs(jobs, world, runPhysics, deltaSeconds)) {
    // Nothing dispatches before a wait, so the partial graph never runs;
    // the caller ends the run.
    core::log_message(core::LogLevel::Error, "engine",
                      "job graph assembly failed");
    static_cast<void>(core::end_frame_graph());
    return false;
  }
  if (!finish_step_graph(jobs)) {
    return false;
  }
  world.commit_update_phase();
  return true;
}

} // namespace engine::runtime

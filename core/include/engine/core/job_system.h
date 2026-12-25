// Declares job system types and APIs for the Engine core engine.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/native_thread.h"
#include "engine/core/thread_index.h"

#include "engine/core/status.h"

namespace engine::core {

using JobFunction = void (*)(void *) noexcept;

/// Jobs one frame graph can hold; a submit past this returns an invalid
/// handle. Public so a producer can size its per-frame tables against it.
inline constexpr std::size_t kMaxJobs = 8192U;

/// One unit of work: function pointer plus opaque data.
struct Job final {
  JobFunction function = nullptr;
  void *data = nullptr;
  /// What the profiler lists it as (profiler.h), alike for the jobs that
  /// share one task out; static storage.
  const char *name = "job";
};

/// Generation-encoded id of a submitted job node.
struct JobHandle final {
  std::uint32_t id = 0U;
};

/// Counters drained by consume_job_stats.
struct JobSystemStats final {
  std::uint64_t jobsExecuted = 0;
  std::uint64_t busyNanoseconds = 0;
  std::uint64_t queueContentionCount = 0;
};

/// Initializes the owning system for job system.
bool initialize_job_system(std::uint32_t workerCount) noexcept;
/// The same, spawning through a caller-supplied table so a test can refuse
/// a worker and drive the rollback: every already-started worker joins,
/// the running flag clears, and the system reports uninitialized.
bool initialize_job_system(std::uint32_t workerCount,
                           const ThreadOps &threadOps) noexcept;
/// Waits for every submitted job, stops the workers and joins them; a
/// no-op when the system is not running. Main thread. The system itself
/// is never destroyed, so a process that calls exit() without this --
/// as Xlib does when the display connection is lost -- still ends, its
/// workers ended with it.
void shutdown_job_system() noexcept;

/// Begins the requested operation or profiling range for frame graph.
bool begin_frame_graph() noexcept;
/// Closes the frame graph once every job has run. InvariantViolated with
/// detail 1 when the job system is not initialized, 2 when no graph is
/// open, 3 when jobs are still pending (wait first), and 4 when dispatch
/// failed (a cyclic graph or a ready-queue overflow dropped jobs); the
/// graph is closed in every case but 3.
Status end_frame_graph() noexcept;

/// Submits work to the owning buffer or system.
JobHandle submit(Job job) noexcept;
/// Orders prerequisite before dependent; false for invalid handles.
bool add_dependency(JobHandle prerequisite, JobHandle dependent) noexcept;
/// Blocks until every job in the current graph completes (or the graph
/// fails), executing ready jobs from that graph meanwhile, whichever
/// thread readied them; never alters current_thread_index(). Call it
/// before end_frame_graph, outside any job: a job that waits for the
/// graph waits for itself.
void wait_all() noexcept;
/// Returns whether is valid handle.
bool is_valid_handle(JobHandle handle) noexcept;

/// Threads that run jobs: the workers plus the main thread, which helps
/// while it waits.
std::uint32_t thread_count() noexcept;

/// Returns and resets the accumulated stats.
JobSystemStats consume_job_stats() noexcept;

} // namespace engine::core

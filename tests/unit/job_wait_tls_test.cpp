// Verifies that engine::core::wait_all never changes the calling thread's
// thread-local worker index (audit M-12): the main thread helps run jobs
// while it waits, and each of those, like each a worker runs, must see the
// index of the thread it runs on, so job stats stay attributed to the
// executing thread.

#include "engine/core/job_system.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>

namespace {

constexpr std::uint32_t kJobsPerGraph = 64U;

/// The thread one job ran on, and the index that thread had there.
struct RunObservation final {
  std::thread::id thread{};
  std::uint32_t index = 0U;
  bool executed = false;
};

RunObservation g_observations[kJobsPerGraph];
/// The thread that waits, set before the graph is dispatched.
std::thread::id g_mainThread{};
/// Jobs of the current graph a worker thread has run.
std::atomic<std::uint32_t> g_workerRuns{0U};

/// Job body: records the thread it runs on and that thread's index.
void observing_job(void *data) noexcept {
  auto *slot = static_cast<RunObservation *>(data);
  slot->thread = std::this_thread::get_id();
  slot->index = engine::core::current_thread_index();
  slot->executed = true;
  if (slot->thread != g_mainThread) {
    g_workerRuns.fetch_add(1U, std::memory_order_release);
    return;
  }

  // The main thread helps run the graph once wait_all dispatches it, and
  // could run every job before a worker is scheduled. A job it takes holds
  // it here until a worker has run one, so the graph is shared however the
  // OS schedules the workers. The deadline only bounds a broken job system.
  // wall-clock: harness-timeout
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while ((g_workerRuns.load(std::memory_order_acquire) == 0U) &&
         // wall-clock: harness-timeout
         (std::chrono::steady_clock::now() < deadline)) {
    std::this_thread::yield();
  }
}

/// Whether every job saw its thread's own index: 0 on the main thread,
/// nonzero on a worker, and one index a thread and one thread an index
/// through the whole graph.
bool indices_follow_threads() noexcept {
  for (const auto &slot : g_observations) {
    if ((slot.index == 0U) != (slot.thread == g_mainThread)) {
      std::fprintf(stderr, "a job on the %s thread saw index %u\n",
                   (slot.thread == g_mainThread) ? "main" : "worker",
                   slot.index);
      return false;
    }
    for (const auto &other : g_observations) {
      if ((slot.thread == other.thread) != (slot.index == other.index)) {
        std::fprintf(stderr, "a thread's index changed: %u and %u\n",
                     slot.index, other.index);
        return false;
      }
    }
  }
  return true;
}

/// Runs one graph of observing jobs; negative when it does not run or a job
/// saw another thread's index, otherwise the number of jobs workers ran.
int run_observed_graph() noexcept {
  for (auto &slot : g_observations) {
    slot = RunObservation{};
  }
  g_mainThread = std::this_thread::get_id();
  g_workerRuns.store(0U, std::memory_order_relaxed);

  if (!engine::core::begin_frame_graph()) {
    return -1;
  }

  engine::core::JobHandle lastHandle{};
  for (std::uint32_t i = 0U; i < kJobsPerGraph; ++i) {
    engine::core::Job job{};
    job.function = &observing_job;
    job.data = &g_observations[i];
    lastHandle = engine::core::submit(job);
    if (!engine::core::is_valid_handle(lastHandle)) {
      return -2;
    }
  }

  engine::core::wait_all();
  if (!engine::core::end_frame_graph()) {
    return -3;
  }

  int workerExecutions = 0;
  for (const auto &slot : g_observations) {
    if (!slot.executed) {
      return -4;
    }
    if (slot.index != 0U) {
      ++workerExecutions;
    }
  }
  return indices_follow_threads() ? workerExecutions : -5;
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!engine::core::initialize_job_system(4U)) {
    std::fprintf(stderr, "job system init failed\n");
    return 1;
  }

  // The main thread's index must stay 0 across a full wait-driven graph.
  if (engine::core::current_thread_index() != 0U) {
    std::fprintf(stderr, "main thread index not 0 at start\n");
    return 2;
  }

  const int result = run_observed_graph();
  if (result < 0) {
    std::fprintf(stderr, "graph run failed (%d)\n", result);
    engine::core::shutdown_job_system();
    return 3;
  }
  if (result == 0) {
    std::fprintf(stderr, "no job ever executed on a worker thread\n");
    engine::core::shutdown_job_system();
    return 4;
  }

  if (engine::core::current_thread_index() != 0U) {
    std::fprintf(stderr, "main thread index not 0 after graphs\n");
    engine::core::shutdown_job_system();
    return 5;
  }

  engine::core::shutdown_job_system();
  std::printf("job_wait_tls_test passed\n");
  return 0;
}

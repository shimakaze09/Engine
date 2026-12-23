// Verifies what wait_all drains (issue #109): every job of the current
// graph, dependencies in order, the one a worker is still running included,
// and nothing of another graph; and that a wait with nothing left to run
// returns at once. With zero workers the main thread is the only executor.

#include "engine/core/job_system.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace {

constexpr std::uint32_t kChainLength = 64U;

std::atomic<std::uint32_t> g_executedCount{0U};
std::atomic<std::uint32_t> g_outOfOrder{0U};
/// Jobs each of two graphs has run.
std::atomic<std::uint32_t> g_graphRuns[2] = {};

/// One link of a dependency chain: its place in it.
struct Link final {
  std::uint32_t place = 0U;
};
Link g_links[kChainLength];

/// Job body: counts executions.
void counting_job(void *) noexcept {
  g_executedCount.fetch_add(1U, std::memory_order_relaxed);
}

/// Job body: a link runs when exactly the links before it have run.
void chained_job(void *data) noexcept {
  const std::uint32_t before =
      g_executedCount.fetch_add(1U, std::memory_order_acq_rel);
  if (before != static_cast<const Link *>(data)->place) {
    g_outOfOrder.fetch_add(1U, std::memory_order_relaxed);
  }
}

/// Job body: counts a run for the graph `data` names.
void graph_job(void *data) noexcept {
  static_cast<std::atomic<std::uint32_t> *>(data)->fetch_add(
      1U, std::memory_order_relaxed);
}

/// Two jobs that keep the waiting thread and the one worker busy at the same
/// time, of which the worker's lasts longer.
struct TwoAtOnce final {
  std::thread::id waiting{};
  std::atomic<std::uint32_t> begun{0U};
  std::atomic<bool> waitReturned{false};
  std::atomic<bool> workerDone{false};
};
TwoAtOnce g_two{};

/// Job body: goes on once both jobs run, so each thread has one of them. The
/// waiting thread's is over at once. The worker's lasts until the wait has
/// returned, which must not happen before the job is over, so it gives up
/// after a while.
void two_at_once_job(void *) noexcept {
  g_two.begun.fetch_add(1U);
  while (g_two.begun.load() < 2U) {
    std::this_thread::yield();
  }
  if (std::this_thread::get_id() == g_two.waiting) {
    return;
  }
  for (int i = 0; (i < 20) && !g_two.waitReturned.load(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  g_two.workerDone.store(true);
}

/// wait_all drains every submitted job, dependencies included and in order.
int run_wait_all_round() noexcept {
  g_executedCount.store(0U, std::memory_order_relaxed);
  g_outOfOrder.store(0U, std::memory_order_relaxed);

  if (!engine::core::begin_frame_graph()) {
    return 30;
  }

  engine::core::JobHandle previous{};
  for (std::uint32_t i = 0U; i < kChainLength; ++i) {
    g_links[i].place = i;
    engine::core::Job job{};
    job.function = &chained_job;
    job.data = &g_links[i];
    const engine::core::JobHandle handle = engine::core::submit(job);
    if (!engine::core::is_valid_handle(handle)) {
      return 31;
    }
    if (engine::core::is_valid_handle(previous) &&
        !engine::core::add_dependency(previous, handle)) {
      return 32;
    }
    previous = handle;
  }

  engine::core::wait_all();
  if (g_executedCount.load(std::memory_order_relaxed) != kChainLength) {
    return 33;
  }
  if (g_outOfOrder.load(std::memory_order_relaxed) != 0U) {
    return 34;
  }

  if (!engine::core::end_frame_graph()) {
    return 35;
  }
  return 0;
}

/// Submits `count` jobs that count for graph `graph`.
bool submit_graph_jobs(std::uint32_t graph, std::uint32_t count) noexcept {
  for (std::uint32_t i = 0U; i < count; ++i) {
    engine::core::Job job{};
    job.function = &graph_job;
    job.data = &g_graphRuns[graph];
    if (!engine::core::is_valid_handle(engine::core::submit(job))) {
      return false;
    }
  }
  return true;
}

/// A wait runs its own graph's jobs once each: a second wait finds nothing,
/// and the next graph's wait runs none of the first one's again.
int run_graph_scope_round() noexcept {
  constexpr std::uint32_t kFirstJobs = 5U;
  constexpr std::uint32_t kSecondJobs = 3U;
  g_graphRuns[0].store(0U, std::memory_order_relaxed);
  g_graphRuns[1].store(0U, std::memory_order_relaxed);

  if (!engine::core::begin_frame_graph() ||
      !submit_graph_jobs(0U, kFirstJobs)) {
    return 40;
  }
  engine::core::wait_all();
  if (g_graphRuns[0].load(std::memory_order_relaxed) != kFirstJobs) {
    return 41;
  }
  engine::core::wait_all();
  if (!engine::core::end_frame_graph() ||
      (g_graphRuns[0].load(std::memory_order_relaxed) != kFirstJobs)) {
    return 42;
  }

  if (!engine::core::begin_frame_graph() ||
      !submit_graph_jobs(1U, kSecondJobs)) {
    return 43;
  }
  engine::core::wait_all();
  if ((g_graphRuns[1].load(std::memory_order_relaxed) != kSecondJobs) ||
      (g_graphRuns[0].load(std::memory_order_relaxed) != kFirstJobs)) {
    return 44;
  }
  if (!engine::core::end_frame_graph()) {
    return 45;
  }
  return 0;
}

/// With nothing left to run itself, the waiting thread waits for the job the
/// worker still runs.
int run_busy_worker_round() noexcept {
  g_two.waiting = std::this_thread::get_id();
  if (!engine::core::begin_frame_graph()) {
    return 60;
  }

  engine::core::Job job{};
  job.function = &two_at_once_job;
  if (!engine::core::is_valid_handle(engine::core::submit(job)) ||
      !engine::core::is_valid_handle(engine::core::submit(job))) {
    return 61;
  }

  engine::core::wait_all();
  const bool done = g_two.workerDone.load();
  g_two.waitReturned.store(true);
  if (!done) {
    return 62;
  }

  if (!engine::core::end_frame_graph()) {
    return 63;
  }
  return 0;
}

/// Unconnected jobs all complete at every worker interleaving.
int run_worker_round() noexcept {
  g_executedCount.store(0U, std::memory_order_relaxed);

  if (!engine::core::begin_frame_graph()) {
    return 50;
  }

  engine::core::Job job{};
  job.function = &counting_job;
  if (!engine::core::is_valid_handle(engine::core::submit(job)) ||
      !engine::core::is_valid_handle(engine::core::submit(job))) {
    return 51;
  }

  engine::core::wait_all();
  if (g_executedCount.load(std::memory_order_relaxed) != 2U) {
    return 52;
  }

  if (!engine::core::end_frame_graph()) {
    return 53;
  }
  return 0;
}

/// Runs one scenario under a fresh job system with the given worker count.
int run_with_workers(std::uint32_t workerCount, int (*round)() noexcept,
                     const char *label) noexcept {
  if (!engine::core::initialize_job_system(workerCount)) {
    std::fprintf(stderr, "job system init failed (%s)\n", label);
    return 1;
  }

  const int result = round();
  engine::core::shutdown_job_system();
  if (result != 0) {
    std::fprintf(stderr, "%s failed with code %d\n", label, result);
  }
  return result;
}

} // namespace

/// Runs this executable or test program.
int main() {
  struct Round final {
    std::uint32_t workers;
    int (*run)() noexcept;
    const char *label;
  };
  constexpr Round kRounds[] = {
      {0U, &run_wait_all_round, "wait_all (zero workers)"},
      {2U, &run_wait_all_round, "wait_all (2 workers)"},
      {0U, &run_graph_scope_round, "graph scope (zero workers)"},
      {2U, &run_graph_scope_round, "graph scope (2 workers)"},
      {1U, &run_busy_worker_round, "busy worker (1 worker)"},
      {4U, &run_worker_round, "worker smoke (4 workers)"},
  };
  for (const Round &round : kRounds) {
    const int result = run_with_workers(round.workers, round.run, round.label);
    if (result != 0) {
      return result;
    }
  }
  return 0;
}

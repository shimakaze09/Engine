// Verifies the job system under a 1,500-job graph run twice: every job
// runs each round, the results hash the same both rounds, and the stats
// counters are drained by consume_job_stats. Whether workers collided on
// the ready queue depends on thread timing, so the contention count is
// only ever reported, never required.

#include "engine/core/bootstrap.h"
#include "engine/core/job_system.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace {

constexpr std::size_t kJobCount = 1500U;

struct StressJobData final {
  std::uint32_t jobIndex = 0U;
  std::uint64_t *output = nullptr;
};

void stress_job(void *userData) noexcept {
  auto *data = static_cast<StressJobData *>(userData);
  if ((data == nullptr) || (data->output == nullptr)) {
    return;
  }

  const std::uint32_t workFactor = (data->jobIndex % 37U) + 1U;
  std::uint64_t value = 0U;

  for (std::uint32_t i = 0U; i < (workFactor * 180U); ++i) {
    value ^= (static_cast<std::uint64_t>(data->jobIndex) * 2654435761ULL) +
             static_cast<std::uint64_t>(i);
    value *= 1099511628211ULL;
  }

  if ((data->jobIndex % 11U) == 0U) {
    for (std::uint32_t i = 0U; i < 2000U; ++i) {
      value ^= static_cast<std::uint64_t>(i + data->jobIndex);
      value *= 16777619ULL;
    }
  }

  *data->output = value;
}

void completion_job(void *) noexcept {}

/// Runs the configured command, loop, or tool for stress round.
std::uint64_t run_stress_round(std::uint64_t *outExecutedJobs,
                               std::uint64_t *outQueueContention) {
  if (!engine::core::begin_frame_graph()) {
    return 0U;
  }

  std::array<StressJobData, kJobCount> jobData =
      std::array<StressJobData, kJobCount>();
  std::array<std::uint64_t, kJobCount> outputs{};

  engine::core::Job completion{};
  completion.function = &completion_job;
  completion.data = nullptr;
  const engine::core::JobHandle completionHandle =
      engine::core::submit(completion);
  if (!engine::core::is_valid_handle(completionHandle)) {
    static_cast<void>(engine::core::end_frame_graph());
    return 0U;
  }

  for (std::size_t i = 0U; i < kJobCount; ++i) {
    jobData[i].jobIndex = static_cast<std::uint32_t>(i);
    jobData[i].output = &outputs[i];

    engine::core::Job job{};
    job.function = &stress_job;
    job.data = &jobData[i];

    const engine::core::JobHandle handle = engine::core::submit(job);
    if (!engine::core::is_valid_handle(handle)) {
      static_cast<void>(engine::core::end_frame_graph());
      return 0U;
    }

    if (!engine::core::add_dependency(handle, completionHandle)) {
      static_cast<void>(engine::core::end_frame_graph());
      return 0U;
    }
  }

  engine::core::wait_all();

  if (!engine::core::end_frame_graph()) {
    return 0U;
  }

  const engine::core::JobSystemStats stats = engine::core::consume_job_stats();
  if (outExecutedJobs != nullptr) {
    *outExecutedJobs = stats.jobsExecuted;
  }
  if (outQueueContention != nullptr) {
    *outQueueContention = stats.queueContentionCount;
  }

  std::uint64_t hash = 1469598103934665603ULL;
  for (std::size_t i = 0U; i < outputs.size(); ++i) {
    hash ^= outputs[i];
    hash *= 1099511628211ULL;
  }

  return hash;
}

} // namespace

/// Runs this executable or test program.
int main() {
  engine::core::CoreConfig config{};
  config.initializePlatform = false;
  if (!engine::core::initialize_core(config)) {
    return 1;
  }

  std::uint64_t executedJobsRound1 = 0U;
  std::uint64_t queueContentionRound1 = 0U;
  const std::uint64_t hashRound1 =
      run_stress_round(&executedJobsRound1, &queueContentionRound1);

  std::uint64_t executedJobsRound2 = 0U;
  std::uint64_t queueContentionRound2 = 0U;
  const std::uint64_t hashRound2 =
      run_stress_round(&executedJobsRound2, &queueContentionRound2);

  // Nothing ran since the last consume, so the counters must be empty.
  const engine::core::JobSystemStats drained =
      engine::core::consume_job_stats();

  engine::core::shutdown_core();

  if ((hashRound1 == 0U) || (hashRound2 == 0U)) {
    return 2;
  }

  if (hashRound1 != hashRound2) {
    return 3;
  }

  if ((executedJobsRound1 < (kJobCount + 1U)) ||
      (executedJobsRound2 < (kJobCount + 1U))) {
    return 4;
  }

  if ((drained.jobsExecuted != 0U) || (drained.queueContentionCount != 0U)) {
    return 5;
  }

  std::printf("scheduler stress: %llu and %llu jobs, queue contention %llu "
              "and %llu\n",
              static_cast<unsigned long long>(executedJobsRound1),
              static_cast<unsigned long long>(executedJobsRound2),
              static_cast<unsigned long long>(queueContentionRound1),
              static_cast<unsigned long long>(queueContentionRound2));

  return 0;
}

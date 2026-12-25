// Implements the console command an agent reads the frame's CPU time with
// (decision 0027): cpu_times, how long the last frames took on the CPU, how
// many jobs they ran, and what each stage, job and step in them took, as the
// profiler averaged them (engine/core/cpu_times.h).

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/core/engine_stats.h"
#include "engine/core/profiler.h"

#include <cstdio>

namespace engine::runtime {

namespace {

constexpr core::ConsoleCommandSpec kCpuTimesSpec{
    "cpu_times",
    "Report how long the last frames took on the CPU, the jobs they ran, and "
    "each stage, job and step in them",
    nullptr,
    0U,
    core::ConsoleValueType::Number,
    "The frames' average CPU time in milliseconds; 0 before one is measured",
    false};

/// Prints one scope's line, set in by two spaces for each scope around it.
void print_scope_time(const core::CpuScopeTime &scope) noexcept {
  char text[160] = {};
  std::snprintf(text, sizeof(text),
                "%*s%s%s, %.1f a frame, %.3f ms average, %.3f peak, "
                "%.3f longest",
                static_cast<int>(2U * scope.depth), "",
                scope.job ? "job " : "", scope.name,
                static_cast<double>(scope.runs),
                static_cast<double>(scope.averageMs),
                static_cast<double>(scope.peakMs),
                static_cast<double>(scope.longestMs));
  core::console_print(text);
}

void cmd_cpu_times(const char *const *, int, void *) noexcept {
  const core::CpuTimes times = core::profiler_cpu_times();
  const core::EngineStats stats = core::get_engine_stats();
  char text[160] = {};
  std::snprintf(text, sizeof(text), "frames measured: %u", times.frames);
  core::console_print(text);
  std::snprintf(text, sizeof(text),
                "frame, %.3f ms average, %.3f peak, %.3f last",
                static_cast<double>(times.averageMs),
                static_cast<double>(times.peakMs),
                static_cast<double>(times.lastMs));
  core::console_print(text);
  std::snprintf(text, sizeof(text),
                "last frame's jobs, %llu, %.1f%% of the threads' time, "
                "%llu waits for their queue",
                static_cast<unsigned long long>(stats.jobsExecuted),
                static_cast<double>(stats.jobUtilizationPct),
                static_cast<unsigned long long>(stats.queueContentionCount));
  core::console_print(text);
  for (const core::CpuScopeTime &scope : times.scopes) {
    print_scope_time(scope);
  }
  if (times.dropped > 0U) {
    std::snprintf(text, sizeof(text), "scopes left out for lack of room: %u",
                  times.dropped);
    core::console_print(text);
  }
  core::console_return_number(static_cast<double>(times.averageMs));
}

} // namespace

void register_agent_cpu_commands() noexcept {
  static_cast<void>(
      core::console_register(kCpuTimesSpec, &cmd_cpu_times, nullptr));
}

} // namespace engine::runtime

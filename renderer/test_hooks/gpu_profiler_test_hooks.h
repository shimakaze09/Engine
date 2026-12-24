// Counts what the GPU profiler was asked to do, for the suites that check
// that a frame marks its passes and that a full query ring drops a frame
// instead of overwriting one.

#pragma once

#include <cstdint>

namespace engine::renderer {

/// Marks since the profiler was initialized, whether or not the device took
/// them. droppedFrames counts frames whose timing was skipped because the
/// query ring slot still held unresolved GPU results.
struct GpuProfilerDebugStats final {
  std::uint64_t beginMarksScene = 0U;
  std::uint64_t endMarksScene = 0U;
  std::uint64_t beginMarksTonemap = 0U;
  std::uint64_t endMarksTonemap = 0U;
  std::uint64_t beginMarksGBuffer = 0U;
  std::uint64_t endMarksGBuffer = 0U;
  std::uint64_t droppedFrames = 0U;
};

GpuProfilerDebugStats gpu_profiler_debug_stats() noexcept;

} // namespace engine::renderer

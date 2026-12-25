// What the frame's work took on the CPU: each named scope the profiler's
// threads opened in one frame (profiler.h), and the averages of the whole
// frame and every scope over some frames. One frame is no measure, since most
// run no fixed step at a high frame rate and the next may run two, and an
// average stands still long enough to read.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace engine::core {

/// The threads whose scopes are recorded, each on a track of its own: the
/// main thread and every worker the job system can start.
inline constexpr std::uint32_t kProfilerTracks = 16U;
/// Scopes one track holds of a frame; past them, or 16 deep, a scope is
/// dropped and counted (CpuTimes::dropped).
inline constexpr std::size_t kProfilerTrackScopes = 512U;
/// The most scopes a frame is recorded with.
inline constexpr std::size_t kProfilerFrameScopes =
    kProfilerTracks * kProfilerTrackScopes;

/// One recorded scope of a finished frame.
struct ProfileEntry final {
  const char *name = nullptr;
  float durationMs = 0.0F;
  /// How many scopes of its track it is inside of, and the entry of the
  /// innermost of them; 0xFFFFFFFF for an outermost one.
  std::uint32_t depth = 0U;
  std::uint32_t parentIndex = 0xFFFFFFFFU;
  /// When it began, from the frame's start.
  float startMs = 0.0F;
  /// The thread it ran on: 0 for the main thread, else a worker's index.
  std::uint32_t track = 0U;
  /// Whether it is around a job, rather than a step of the thread's own work.
  bool job = false;
};

/// What one scope took, every run of it in a frame together, over
/// CpuTimes::frames frames. A frame it did not run in counts as 0.
struct CpuScopeTime final {
  /// What it was opened as; static storage.
  const char *name = "";
  /// How many scopes it is inside of: the row it belongs to is the nearest
  /// one above it with a smaller depth.
  std::uint32_t depth = 0U;
  /// Whether it is a job, which has a row of its own whichever thread it
  /// ran on. A stage that runs jobs while it waits for them has their time
  /// in its own as well.
  bool job = false;
  /// Runs a frame, on average.
  float runs = 0.0F;
  float averageMs = 0.0F;
  /// In the frame it took most in.
  float peakMs = 0.0F;
  /// The longest single run: beside the average of a scope that runs in
  /// many jobs at once, how even they are.
  float longestMs = 0.0F;
};

/// The CPU times of a finished set of frames.
struct CpuTimes final {
  /// How many frames these cover; 0 before one is finished.
  std::uint32_t frames = 0U;
  /// From the frame's start to its end (profiler_begin_frame).
  float averageMs = 0.0F;
  float peakMs = 0.0F;
  /// In the newest frame, which may have come after the set.
  float lastMs = 0.0F;
  /// Scopes those frames opened and had no room for, so that the rows are
  /// short of them.
  std::uint32_t dropped = 0U;
  /// Each scope that ran, in the order they start and each followed by those
  /// inside it. Valid until the next profiler_end_frame.
  std::span<const CpuScopeTime> scopes{};
};

} // namespace engine::core

// Declares FrameRateWindow, which averages the frame rate the engine stats
// publish over half a second and samples the process's memory as often: a
// single frame's rate swings by several frames a second on a millisecond of
// present jitter, and reading the memory opens a file on Linux.

#pragma once

#include <cstdint>

namespace engine::runtime {

/// The frame rate and memory use to show. One thread at a time.
class FrameRateWindow final {
public:
  /// Counts a frame that came `presentedMs` milliseconds after the one
  /// before it.
  void add(double presentedMs) noexcept;

  /// Frames a second over the last half second counted in full; before
  /// there is one, the last frame's own rate, or 0 when it took no time.
  float fps() const noexcept { return m_fps; }
  /// The memory the process used, in megabytes, when that half second
  /// ended, or at the first frame; negative before any.
  float memory_mb() const noexcept { return m_memoryMb; }

private:
  double m_seconds = 0.0;
  std::uint32_t m_frames = 0U;
  bool m_averaged = false;
  float m_fps = 0.0F;
  float m_memoryMb = -1.0F;
};

} // namespace engine::runtime

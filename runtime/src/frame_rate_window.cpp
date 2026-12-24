// Implements FrameRateWindow (frame_rate_window.h).

#include "frame_rate_window.h"

#include "engine/core/platform.h"

namespace engine::runtime {

namespace {

constexpr double kWindowSeconds = 0.5;

float process_memory_mb() noexcept {
  return static_cast<float>(static_cast<double>(core::process_memory_bytes()) /
                            (1024.0 * 1024.0));
}

} // namespace

void FrameRateWindow::add(double presentedMs) noexcept {
  m_seconds += presentedMs / 1000.0;
  ++m_frames;
  const bool full = m_seconds >= kWindowSeconds;
  if (full || (m_memoryMb < 0.0F)) {
    m_memoryMb = process_memory_mb();
  }
  if (full) {
    m_fps = static_cast<float>(static_cast<double>(m_frames) / m_seconds);
    m_averaged = true;
    m_seconds = 0.0;
    m_frames = 0U;
  } else if (!m_averaged) {
    m_fps =
        (presentedMs > 0.0) ? static_cast<float>(1000.0 / presentedMs) : 0.0F;
  }
}

} // namespace engine::runtime

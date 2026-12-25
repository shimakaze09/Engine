// Adds up the scopes of each frame by what they are and where they are
// opened, and averages them over a set of frames (cpu_times.h). It reads no
// clock and names no thread: the profiler hands it each finished frame, and a
// test can hand it any. Main thread only; allocates nothing.

#pragma once

#include "engine/core/cpu_times.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace engine::core {

/// Frames one set of averages covers: half a second at 60 a second, as the
/// GPU's times do.
inline constexpr std::uint32_t kCpuTimesWindow = 30U;
/// Scopes that may be told apart; one past them is counted as dropped.
inline constexpr std::size_t kMaxCpuScopes = 128U;

/// Owns the averages of one profiler.
class CpuScopeTally final {
public:
  /// Counts one finished frame of `frameMs`: its scopes, each after the one
  /// it is inside of, and how many more its threads had to drop. The first
  /// frame is a set of its own, so that there is something to read at once.
  void count_frame(std::span<const ProfileEntry> entries, float frameMs,
                   std::uint32_t dropped) noexcept;

  /// The averages of the last finished set; `scopes` is valid until the next
  /// count_frame.
  CpuTimes times() const noexcept;

private:
  using RowIndex = std::uint16_t;
  static constexpr RowIndex kNoRow = 0xFFFFU;

  /// One scope, told apart by its name and the row it is inside of.
  struct Row final {
    const char *name = nullptr;
    RowIndex firstChild = kNoRow;
    RowIndex nextSibling = kNoRow;
    bool job = false;
    /// When its first run began in the newest frame that had one, which is
    /// the order it is listed in.
    float startMs = 0.0F;
    /// In the frame being counted.
    float frameMs = 0.0F;
    std::uint32_t frameRuns = 0U;
    /// Over the set being counted.
    double totalMs = 0.0;
    float peakMs = 0.0F;
    float longestMs = 0.0F;
    std::uint32_t runs = 0U;
  };

  /// The row of `entry` inside `parent`, or among the outermost, added when
  /// it is new; kNoRow when there is no room for it.
  RowIndex row_of(const ProfileEntry &entry, RowIndex parent) noexcept;
  void close_frame(float frameMs) noexcept;
  void publish() noexcept;
  /// Of the siblings from `first`, the one that starts next after `after`,
  /// or first of all after kNoRow; kNoRow past the last.
  RowIndex next_started(RowIndex first, RowIndex after) const noexcept;
  /// Publishes the siblings from `first`, each followed by those inside it.
  void publish_rows(RowIndex first, std::uint32_t depth) noexcept;
  void start_over() noexcept;

  std::array<Row, kMaxCpuScopes> m_rows = std::array<Row, kMaxCpuScopes>();
  std::size_t m_rowCount = 0U;
  RowIndex m_firstRoot = kNoRow;
  /// The row each of the frame's scopes went to, for those inside it.
  std::array<RowIndex, kProfilerFrameScopes> m_rowOf{};

  std::uint32_t m_frames = 0U;
  std::uint32_t m_dropped = 0U;
  double m_totalMs = 0.0;
  float m_peakMs = 0.0F;

  std::array<CpuScopeTime, kMaxCpuScopes> m_published =
      std::array<CpuScopeTime, kMaxCpuScopes>();
  std::size_t m_publishedCount = 0U;
  CpuTimes m_times{};
};

} // namespace engine::core

// Implements the CPU profiler (profiler.h): a track of scopes for each
// thread, which that thread alone writes and the main thread empties at the
// frame's end, and the averages over the frames (cpu_scope_tally.h).

#include "engine/core/profiler.h"

#include "cpu_scope_tally.h"
#include "engine/core/logging.h"
#include "engine/core/thread_index.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <new>
#include <thread>

namespace engine::core {

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::uint32_t kNoParent = 0xFFFFFFFFU;
constexpr std::uint32_t kMaxDepth = 16U;
constexpr auto kTrackScopes = static_cast<std::uint32_t>(kProfilerTrackScopes);
/// A track's last places are kept for the scopes nothing or one is around, so
/// a frame with more jobs than a track holds loses some of the jobs and none
/// of the stages that ran them.
constexpr std::uint32_t kOutermostScopes = 64U;
constexpr std::uint32_t kOutermostDepth = 2U;

static_assert((kTrackScopes & (kTrackScopes - 1U)) == 0U,
              "a track's positions wrap around past 2^32 scopes, and must "
              "still name the same places");

float milliseconds(Clock::duration time) noexcept {
  return std::chrono::duration<float, std::milli>(time).count();
}

/// One scope as its thread wrote it.
struct Scope final {
  const char *name = nullptr;
  Clock::time_point begin{};
  Clock::time_point end{};
  /// How many scopes before it on the track the one it is inside of was
  /// opened; 0 for none.
  std::uint16_t parentDistance = 0U;
  std::uint8_t depth = 0U;
  ProfileScopeKind kind = ProfileScopeKind::Step;
};

/// What the main thread collected of the last finished frame.
struct FrameScopes final {
  /// When the frame that runs now began, the finished one between frames.
  Clock::time_point start{};
  /// What the finished one took.
  float ms = 0.0F;
  std::array<ProfileEntry, kProfilerFrameScopes> entries =
      std::array<ProfileEntry, kProfilerFrameScopes>();
  std::size_t count = 0U;
  std::uint32_t dropped = 0U;
};

/// One thread's scopes: a ring that thread writes and the main thread reads.
/// A scope's position counts from the track's first; `m_finished` hands over
/// those before it, and `m_taken` gives their places back.
class alignas(64) Track final {
public:
  /// By the track's thread.
  bool begin(const char *name, ProfileScopeKind kind) noexcept {
    const std::uint32_t held =
        m_written - m_taken.load(std::memory_order_acquire);
    const std::uint32_t room = (m_depth < kOutermostDepth)
                                   ? kTrackScopes
                                   : (kTrackScopes - kOutermostScopes);
    if ((held >= room) || (m_depth >= kMaxDepth)) {
      m_dropped.fetch_add(1U, std::memory_order_relaxed);
      return false;
    }
    Scope &scope = m_scopes[m_written % kTrackScopes];
    scope.name = name;
    scope.parentDistance =
        (m_depth > 0U)
            ? static_cast<std::uint16_t>(m_written - m_open[m_depth - 1U])
            : std::uint16_t{0U};
    scope.depth = static_cast<std::uint8_t>(m_depth);
    scope.kind = kind;
    m_open[m_depth] = m_written;
    ++m_depth;
    ++m_written;
    scope.begin = Clock::now();
    return true;
  }

  /// By the track's thread. Scopes are handed over a whole tree at a time,
  /// so one is never read without those around it.
  void end() noexcept {
    if (m_depth == 0U) {
      return;
    }
    --m_depth;
    m_scopes[m_open[m_depth] % kTrackScopes].end = Clock::now();
    if (m_depth == 0U) {
      m_finished.store(m_written, std::memory_order_release);
    }
  }

  /// By the track's thread: hands over what it has written, a scope still
  /// open as if it ended `now`.
  void hand_over(Clock::time_point now) noexcept {
    for (std::uint32_t i = 0U; i < m_depth; ++i) {
      m_scopes[m_open[i] % kTrackScopes].end = now;
    }
    m_finished.store(m_written, std::memory_order_release);
  }

  /// Forgets every scope. By the track's thread, or while that does not run.
  void clear() noexcept {
    m_depth = 0U;
    m_finished.store(m_written, std::memory_order_release);
    m_taken.store(m_written, std::memory_order_release);
    m_dropped.store(0U, std::memory_order_relaxed);
  }

  /// By the main thread: moves what was handed over to the end of `frame`.
  void take(std::uint32_t track, FrameScopes &frame) noexcept {
    const std::uint32_t finished = m_finished.load(std::memory_order_acquire);
    std::uint32_t at = m_taken.load(std::memory_order_relaxed);
    for (; at != finished; ++at, ++frame.count) {
      const Scope &scope = m_scopes[at % kTrackScopes];
      ProfileEntry &entry = frame.entries[frame.count];
      entry.name = scope.name;
      entry.durationMs = milliseconds(scope.end - scope.begin);
      entry.depth = scope.depth;
      entry.parentIndex =
          (scope.parentDistance > 0U)
              ? static_cast<std::uint32_t>(frame.count - scope.parentDistance)
              : kNoParent;
      entry.startMs = milliseconds(scope.begin - frame.start);
      entry.track = track;
      entry.job = scope.kind == ProfileScopeKind::Job;
    }
    m_taken.store(finished, std::memory_order_release);
    frame.dropped += m_dropped.exchange(0U, std::memory_order_relaxed);
  }

private:
  // The thread's own.
  std::array<Scope, kProfilerTrackScopes> m_scopes =
      std::array<Scope, kProfilerTrackScopes>();
  std::array<std::uint32_t, kMaxDepth> m_open{};
  std::uint32_t m_depth = 0U;
  std::uint32_t m_written = 0U;
  // Shared with the main thread.
  std::atomic<std::uint32_t> m_finished = 0U;
  std::atomic<std::uint32_t> m_taken = 0U;
  std::atomic<std::uint32_t> m_dropped = 0U;
};

/// Everything the profiler holds.
struct Profiler final {
  /// The thread of track 0: whichever one initialized the profiler. Compared
  /// rather than assumed, because a thread index of 0 is not the same
  /// question -- a thread that never took an index reads 0 too.
  std::thread::id mainThread{};
  /// A refusal is logged once; a thread that opens a scope each frame would
  /// otherwise log forever.
  std::atomic<bool> refusalReported = false;
  std::array<Track, kProfilerTracks> tracks{};
  FrameScopes frame{};
  CpuScopeTally tally{};
};

// Made by the first initialize_profiler and never destroyed: a process that
// calls exit() leaves workers running, and one may be inside a scope.
Profiler *g_profiler = nullptr;
std::atomic<bool> g_profilerRunning = false;

Profiler *running_profiler() noexcept {
  return g_profilerRunning.load(std::memory_order_acquire) ? g_profiler
                                                           : nullptr;
}

/// The calling thread's track; null for a thread without one.
Track *own_track(Profiler &profiler) noexcept {
  const std::uint32_t index = current_thread_index();
  const bool stranger = (index == 0U)
                            ? (std::this_thread::get_id() != profiler.mainThread)
                            : (index >= profiler.tracks.size());
  return stranger ? nullptr : &profiler.tracks[index];
}

} // namespace

bool initialize_profiler() noexcept {
  if (g_profilerRunning.load(std::memory_order_acquire)) {
    return true;
  }
  if (g_profiler == nullptr) {
    g_profiler = new (std::nothrow) Profiler();
  }
  if (g_profiler == nullptr) {
    log_message(LogLevel::Error, "profiler", "no memory for the profiler");
    return false;
  }
  g_profiler->mainThread = std::this_thread::get_id();
  g_profiler->refusalReported.store(false, std::memory_order_relaxed);
  g_profilerRunning.store(true, std::memory_order_release);
  return true;
}

void shutdown_profiler() noexcept {
  g_profilerRunning.store(false, std::memory_order_release);
  if (g_profiler == nullptr) {
    return;
  }
  for (Track &track : g_profiler->tracks) {
    track.clear();
  }
  g_profiler->frame.count = 0U;
  g_profiler->frame.start = {};
  g_profiler->frame.ms = 0.0F;
  g_profiler->tally = CpuScopeTally{};
}

void profiler_begin_frame() noexcept {
  if (Profiler *const profiler = running_profiler(); profiler != nullptr) {
    profiler->tracks[0].clear();
    profiler->frame.start = Clock::now();
  }
}

void profiler_end_frame() noexcept {
  Profiler *const profiler = running_profiler();
  if (profiler == nullptr) {
    return;
  }
  const Clock::time_point end = Clock::now();
  FrameScopes &frame = profiler->frame;
  frame.ms = milliseconds(end - frame.start);
  frame.count = 0U;
  frame.dropped = 0U;
  profiler->tracks[0].hand_over(end);
  for (std::uint32_t i = 0U; i < kProfilerTracks; ++i) {
    profiler->tracks[i].take(i, frame);
  }
  profiler->tally.count_frame({frame.entries.data(), frame.count}, frame.ms,
                              frame.dropped);
}

bool profiler_begin_scope(const char *name, ProfileScopeKind kind) noexcept {
  Profiler *const profiler = running_profiler();
  if (profiler == nullptr) {
    return false;
  }
  Track *const track = own_track(*profiler);
  if (track != nullptr) {
    return track->begin(name, kind);
  }
  if (!profiler->refusalReported.exchange(true, std::memory_order_relaxed)) {
    log_message(LogLevel::Warning, "profiler",
                "a scope was opened on a thread that is neither the main "
                "thread nor a job worker, and ignored");
  }
  return false;
}

void profiler_end_scope() noexcept {
  // A thread without a track had its begin refused, so there is nothing of
  // its own to close; silent, because the begin said it.
  Profiler *const profiler = running_profiler();
  if (Track *const track =
          (profiler != nullptr) ? own_track(*profiler) : nullptr;
      track != nullptr) {
    track->end();
  }
}

ProfileScope::ProfileScope(const char *name, ProfileScopeKind kind) noexcept
    : m_active(profiler_begin_scope(name, kind)) {}

ProfileScope::~ProfileScope() noexcept {
  if (m_active) {
    profiler_end_scope();
  }
}

std::size_t profiler_get_entries(ProfileEntry *out,
                                 std::size_t maxEntries) noexcept {
  const Profiler *const profiler = running_profiler();
  if ((out == nullptr) || (profiler == nullptr)) {
    return 0U;
  }
  const FrameScopes &frame = profiler->frame;
  const std::size_t count = std::min(frame.count, maxEntries);
  std::copy_n(frame.entries.begin(), count, out);
  return count;
}

float profiler_frame_time_ms() noexcept {
  const Profiler *const profiler = running_profiler();
  return (profiler != nullptr) ? profiler->frame.ms : 0.0F;
}

CpuTimes profiler_cpu_times() noexcept {
  const Profiler *const profiler = running_profiler();
  return (profiler != nullptr) ? profiler->tally.times() : CpuTimes{};
}

bool profiler_compute_flame_starts(const ProfileEntry *entries,
                                   std::size_t count, float *outStartMs,
                                   std::uint32_t *outMaxDepth) noexcept {
  if ((entries == nullptr) || (outStartMs == nullptr)) {
    return false;
  }
  // The earliest the next scope directly inside each entry may start, and
  // the track's next outermost one.
  std::array<float, kMaxFlameEntries> insideFrom{};
  float outermostFrom = 0.0F;
  std::uint32_t maxDepth = 0U;
  const std::size_t laidOut = std::min(count, kMaxFlameEntries);
  for (std::size_t i = 0U; i < laidOut; ++i) {
    const ProfileEntry &entry = entries[i];
    maxDepth = std::max(maxDepth, entry.depth);
    if ((i > 0U) && (entry.track != entries[i - 1U].track)) {
      outermostFrom = 0.0F;
    }
    float &from = (entry.parentIndex < i) ? insideFrom[entry.parentIndex]
                                          : outermostFrom;
    outStartMs[i] = std::max(entry.startMs, from);
    insideFrom[i] = outStartMs[i];
    from = outStartMs[i] + entry.durationMs;
  }
  if (outMaxDepth != nullptr) {
    *outMaxDepth = maxDepth;
  }
  return count <= kMaxFlameEntries;
}

} // namespace engine::core

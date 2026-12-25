// Declares the CPU profiler: the named scopes a frame's work opens, on the
// main thread and on the job system's workers, and what they took.
//
// Each of those threads writes its scopes to a track of its own, without a
// lock: the thread that initialized the profiler to track 0, a worker to the
// track of its thread index. The main thread reads them all at the frame's
// end, when the frame's jobs are done; should one still run, its scopes count
// in the frame it ends in. Any other thread has no track, so a scope it opens
// is refused, which is logged once.

#pragma once

#include "engine/core/cpu_times.h"

#include <cstddef>
#include <cstdint>

namespace engine::core {

/// Starts the profiler, whose main thread is the caller, before the job
/// system starts its workers. False when its memory is refused.
bool initialize_profiler() noexcept;
/// Stops the profiler and forgets what it measured, after the job system has
/// stopped its workers.
void shutdown_profiler() noexcept;

/// Starts a frame: clears the main thread's scopes and stamps its start. Main
/// thread, outside any scope.
void profiler_begin_frame() noexcept;
/// Ends the frame: stamps its end and collects every track's scopes, one the
/// main thread still has open as if it closed here. Main thread.
void profiler_end_frame() noexcept;

/// What a scope is around.
enum class ProfileScopeKind : std::uint8_t {
  /// A step of the thread's own work, part of the scope it is opened in.
  Step,
  /// A job, which the thread runs for whoever submitted it.
  Job,
};

/// Opens a scope on the calling thread's track; `name` has static storage.
/// False if it was not recorded -- the profiler is not running, the track is
/// full, the nesting is too deep, or the thread has no track -- and then
/// nothing is to be closed.
bool profiler_begin_scope(
    const char *name, ProfileScopeKind kind = ProfileScopeKind::Step) noexcept;
/// Closes the innermost scope the calling thread has open.
void profiler_end_scope() noexcept;

/// RAII helper: opens a named scope for the enclosing block.
struct ProfileScope final {
  /// Opens the named scope.
  explicit ProfileScope(const char *name,
                        ProfileScopeKind kind = ProfileScopeKind::Step) noexcept;
  ~ProfileScope() noexcept;
  ProfileScope(const ProfileScope &) = delete;
  ProfileScope &operator=(const ProfileScope &) = delete;

private:
  bool m_active = false;
};

/// Copies the last finished frame's scopes into `out`, track by track and in
/// each in the order they were opened, so a scope comes after the one it is
/// inside of; at most `maxEntries` of them, and returns how many. Main thread.
std::size_t profiler_get_entries(ProfileEntry *out,
                                 std::size_t maxEntries) noexcept;
/// Duration of the last completed frame in milliseconds, the same until the
/// next one ends. Main thread.
float profiler_frame_time_ms() noexcept;
/// What the frames took on average and each scope of them
/// (cpu_times.h), whatever thread it ran on. Main thread.
CpuTimes profiler_cpu_times() noexcept;

/// Entries profiler_compute_flame_starts lays out at once.
inline constexpr std::size_t kMaxFlameEntries = 1024U;
/// Where to draw each entry on its track's time line, in `outStartMs`: when
/// it began, but never before its parent or the end of the sibling before it,
/// which rounding could put it. `outMaxDepth`, if given, takes the largest
/// depth. False on bad input, and with the first kMaxFlameEntries laid out
/// when there are more.
bool profiler_compute_flame_starts(const ProfileEntry *entries,
                                   std::size_t count, float *outStartMs,
                                   std::uint32_t *outMaxDepth) noexcept;

// NOLINTNEXTLINE(cppcoreguidelines-macro-usage)
#define ENGINE_PROFILE_CONCAT_(a, b) a##b
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage)
#define ENGINE_PROFILE_CONCAT(a, b) ENGINE_PROFILE_CONCAT_(a, b)
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage)
#define ENGINE_PROFILE_SCOPE(name)                                             \
  ::engine::core::ProfileScope ENGINE_PROFILE_CONCAT(engineProfileScope_,      \
                                                     __LINE__)(name)

// NOLINTNEXTLINE(cppcoreguidelines-macro-usage)
#define PROFILE_SCOPE(name) ENGINE_PROFILE_SCOPE(name)

} // namespace engine::core

// Verifies the profiler's tracks (profiler.h) with the job system's threads
// (#1021): the jobs of a two-worker graph come back on the track of the
// thread each ran on, with their names, order and nesting, whichever thread
// that was; one that outlives its frame counts in the next; a scope still
// open at the frame's end closes there; whoever reads in the middle of a frame
// gets the last one whole, with its time; a track holds as many scopes as it
// says, in every frame, and a frame past that loses only the scopes in the
// middle of its jobs, and says how many; and only a thread that is neither the
// main one nor a worker is refused, once in the log. Counts and order are
// asserted, never how long anything took.

#include "engine/core/job_system.h"
#include "engine/core/logging.h"
#include "engine/core/native_thread.h"
#include "engine/core/profiler.h"

#include "../test_harness.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace engine::core;
using engine::tests::TestContext;

constexpr std::uint32_t kNone = 0xFFFFFFFFU;

std::vector<ProfileEntry> frame_entries() {
  std::vector<ProfileEntry> entries(kProfilerFrameScopes);
  entries.resize(profiler_get_entries(entries.data(), entries.size()));
  return entries;
}

/// One track's scopes as text: each name indented by its depth, a job's in
/// brackets.
std::string track_text(const std::vector<ProfileEntry> &entries,
                       std::uint32_t track) {
  std::string text;
  for (const ProfileEntry &entry : entries) {
    if (entry.track == track) {
      text += std::string(entry.depth, ' ') +
              (entry.job ? "[" + std::string(entry.name) + "]" : entry.name) +
              "\n";
    }
  }
  return text;
}

/// Every scope lies inside its parent, which is of its own track, one less
/// deep, and before it.
bool nests(const std::vector<ProfileEntry> &entries) {
  for (std::size_t i = 0U; i < entries.size(); ++i) {
    const ProfileEntry &entry = entries[i];
    if (entry.parentIndex == kNone) {
      if (entry.depth != 0U) {
        return false;
      }
      continue;
    }
    if ((entry.parentIndex >= i) ||
        (entries[entry.parentIndex].track != entry.track) ||
        ((entries[entry.parentIndex].depth + 1U) != entry.depth) ||
        (entry.startMs < entries[entry.parentIndex].startMs)) {
      return false;
    }
  }
  return true;
}

/// Holds the jobs of a graph until as many run at once, so that each of
/// them has a thread to itself.
struct Meeting final {
  std::atomic<std::uint32_t> arrived = 0U;
  std::uint32_t expected = 0U;
};

void meet(void *data) noexcept {
  auto &meeting = *static_cast<Meeting *>(data);
  PROFILE_SCOPE("meet");
  meeting.arrived.fetch_add(1U, std::memory_order_acq_rel);
  while (meeting.arrived.load(std::memory_order_acquire) < meeting.expected) {
    std::this_thread::yield();
  }
  { PROFILE_SCOPE("greet"); }
}

void do_nothing(void * /*data*/) noexcept {}

/// Three threads, three jobs that wait for one another, then one after them.
void check_graph(TestContext &t) {
  Meeting meeting{};
  meeting.expected = 3U;
  profiler_begin_frame();
  {
    PROFILE_SCOPE("frame");
    t.check(begin_frame_graph(), "open a graph");
    const JobHandle last = submit({&do_nothing, nullptr, "after"});
    for (int i = 0; i < 3; ++i) {
      t.check(add_dependency(submit({&meet, &meeting, "together"}), last),
              "a job before the last");
    }
    PROFILE_SCOPE("wait");
    wait_all();
    t.check(end_frame_graph().succeeded(), "the graph ran");
  }
  profiler_end_frame();

  const std::vector<ProfileEntry> entries = frame_entries();
  t.check(nests(entries), "scopes nest on their own track");
  std::uint32_t after = 0U;
  for (std::uint32_t track = 0U; track < 3U; ++track) {
    std::string text = track_text(entries, track);
    // The last job goes to whichever thread is free first.
    const std::string lastJob = (track == 0U) ? "  [after]\n" : "[after]\n";
    if (const std::size_t at = text.rfind(lastJob); at != std::string::npos) {
      text.erase(at, lastJob.size());
      ++after;
    }
    const std::string job = (track == 0U)
                                ? "frame\n wait\n  [together]\n   meet\n"
                                  "    greet\n"
                                : "[together]\n meet\n  greet\n";
    t.check(text == job, "each thread's track holds the job it ran");
  }
  t.check(after == 1U, "the last job is on one track, after the others");
  t.check(std::is_sorted(entries.begin(), entries.end(),
                         [](const ProfileEntry &a, const ProfileEntry &b) {
                           return a.track < b.track;
                         }),
          "tracks come one after the other, the main thread's first");
}

/// A thread that takes a worker's index, as the job system's do when they
/// start, and runs `body`: a worker that does just what a test asks.
class Worker final {
public:
  Worker(std::uint32_t index, void (*body)() noexcept) noexcept
      : m_index(index), m_body(body) {
    m_started = m_thread.spawn(&run, this);
  }
  ~Worker() noexcept { finish(); }
  Worker(const Worker &) = delete;
  Worker &operator=(const Worker &) = delete;

  /// Waits for the body to return; false if it never started.
  bool finish() noexcept {
    m_thread.join();
    return m_started;
  }

private:
  static void run(void *data) noexcept {
    auto &self = *static_cast<Worker *>(data);
    set_current_thread_index(self.m_index);
    self.m_body();
  }

  std::uint32_t m_index = 0U;
  void (*m_body)() noexcept = nullptr;
  bool m_started = false;
  NativeThread m_thread{};
};

std::atomic<bool> g_scopeIsOpen = false;
std::atomic<bool> g_scopeMayClose = false;

void hold_a_scope_open() noexcept {
  PROFILE_SCOPE("long");
  { PROFILE_SCOPE("done"); }
  g_scopeIsOpen.store(true, std::memory_order_release);
  while (!g_scopeMayClose.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }
}

/// A worker's scope is never half read: it is in the frame it ends in, with
/// those inside it.
void check_scope_past_the_frame(TestContext &t) {
  profiler_begin_frame();
  Worker worker(5U, &hold_a_scope_open);
  while (!g_scopeIsOpen.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }
  profiler_end_frame();
  t.check(frame_entries().empty(), "a scope still open is in no frame yet");

  profiler_begin_frame();
  g_scopeMayClose.store(true, std::memory_order_release);
  t.check(worker.finish(), "the worker ran");
  profiler_end_frame();
  const std::vector<ProfileEntry> entries = frame_entries();
  t.check(track_text(entries, 5U) == "long\n done\n",
          "it is in the frame it ended in, whole");
  t.check(nests(entries) && (entries.front().startMs < 0.0F),
          "and began before that frame did");
}

/// The frame's own scope is open when the frame ends, so its time is known
/// only if it is closed there.
void check_open_scope(TestContext &t) {
  profiler_begin_frame();
  t.check(profiler_begin_scope("whole frame"), "open a scope");
  { PROFILE_SCOPE("inside"); }
  profiler_end_frame();
  profiler_end_scope();
  const std::vector<ProfileEntry> entries = frame_entries();
  t.check(track_text(entries, 0U) == "whole frame\n inside\n",
          "a scope open at the frame's end is in the frame");
  t.check(entries.front().durationMs >= entries.back().durationMs,
          "and as long as what it is around");
  profiler_begin_frame();
  profiler_end_frame();
  t.check(frame_entries().empty(), "and is not in the next one");
}

/// The Profiler panel reads in the middle of a frame. What it gets is the last
/// one's, the time as well as the scopes that fill it.
void check_reading_mid_frame(TestContext &t) {
  profiler_begin_frame();
  { PROFILE_SCOPE("last"); }
  profiler_end_frame();
  const float lastMs = profiler_frame_time_ms();
  profiler_begin_frame();
  {
    PROFILE_SCOPE("running");
    t.check(track_text(frame_entries(), 0U) == "last\n",
            "the last frame's scopes are read until the next one ends");
    t.check(profiler_frame_time_ms() == lastMs, "and so is its time");
  }
  profiler_end_frame();
}

/// Opens and closes `count` scopes one after another; how many were recorded.
std::size_t open_in_a_row(std::size_t count) noexcept {
  std::size_t recorded = 0U;
  for (std::size_t i = 0U; i < count; ++i) {
    if (profiler_begin_scope("one of many")) {
      profiler_end_scope();
      ++recorded;
    }
  }
  return recorded;
}

void check_capacity(TestContext &t) {
  profiler_begin_frame();
  t.check(open_in_a_row(kProfilerTrackScopes + 1U) == kProfilerTrackScopes,
          "the one scope past a full track is refused");
  profiler_end_frame();
  t.check((frame_entries().size() == kProfilerTrackScopes) &&
              (profiler_cpu_times().dropped == 1U),
          "and counted, beside all of the others");

  profiler_begin_frame();
  t.check(open_in_a_row(kProfilerTrackScopes) == kProfilerTrackScopes,
          "the next frame has every place again");
  profiler_end_frame();
  t.check(frame_entries().size() == kProfilerTrackScopes,
          "and a scope in each");
}

constexpr std::uint32_t kJobs = 100U;
constexpr std::uint32_t kStepsPerJob = 10U;

/// More scopes than a track holds, most of them deep inside.
void overfill() noexcept {
  PROFILE_SCOPE("stage");
  for (std::uint32_t job = 0U; job < kJobs; ++job) {
    const ProfileScope scope("chunk", ProfileScopeKind::Job);
    for (std::uint32_t step = 0U; step < kStepsPerJob; ++step) {
      PROFILE_SCOPE("step");
    }
  }
}

void check_full_track(TestContext &t) {
  static_assert(1U + kJobs + (kJobs * kStepsPerJob) > kProfilerTrackScopes);
  profiler_begin_frame();
  overfill();
  Worker worker(1U, &overfill);
  t.check(worker.finish(), "a second track fills up as well");
  profiler_end_frame();

  const std::vector<ProfileEntry> entries = frame_entries();
  for (std::uint32_t track = 0U; track < 2U; ++track) {
    std::uint32_t stages = 0U;
    std::uint32_t jobs = 0U;
    for (const ProfileEntry &entry : entries) {
      const bool mine = entry.track == track;
      stages += (mine && (entry.depth == 0U)) ? 1U : 0U;
      jobs += (mine && entry.job) ? 1U : 0U;
    }
    t.check((stages == 1U) && (jobs == kJobs),
            "a full track still has its stage and every job");
  }
  t.check(nests(entries), "and what it has nests");
  constexpr std::size_t kOpened = 2U * (1U + kJobs + (kJobs * kStepsPerJob));
  t.check((entries.size() < kOpened) &&
              (profiler_cpu_times().dropped == (kOpened - entries.size())),
          "and what it has not is counted");
}

std::uint32_t g_accepted = 0U;
std::atomic<bool> g_writing = false;

void write_many() noexcept {
  for (int i = 0; i < 20000; ++i) {
    const bool outer = profiler_begin_scope("outer");
    const bool inner = outer && profiler_begin_scope("inner");
    if (inner) {
      profiler_end_scope();
    }
    if (outer) {
      profiler_end_scope();
    }
    g_accepted += (outer ? 1U : 0U) + (inner ? 1U : 0U);
  }
  g_writing.store(false, std::memory_order_release);
}

/// Frames that end while a worker writes, its ring going round many times,
/// lose none of what it was told was recorded and never see half a tree.
void check_writing_while_frames_end(TestContext &t) {
  g_writing.store(true, std::memory_order_relaxed);
  Worker worker(2U, &write_many);
  std::size_t read = 0U;
  bool whole = true;
  for (bool last = false; !last;) {
    // Asked before the frame, so one more follows the writer's last scope.
    last = !g_writing.load(std::memory_order_acquire);
    profiler_begin_frame();
    profiler_end_frame();
    const std::vector<ProfileEntry> entries = frame_entries();
    read += entries.size();
    whole =
        whole && nests(entries) &&
        (entries.empty() || (std::strcmp(entries.front().name, "outer") == 0));
  }
  t.check(worker.finish(), "the writer ran");
  t.check(whole, "every frame's scopes are whole trees");
  t.check(read == g_accepted, "and all that were recorded are read once");
}

std::uint32_t g_warnings = 0U;
void count_warnings(LogLevel level, const char *, const char *,
                    void *) noexcept {
  g_warnings += (level == LogLevel::Warning) ? 1U : 0U;
}

std::atomic<std::uint32_t> g_refused = 0U;
void open_as_a_stranger(void * /*data*/) noexcept {
  for (int i = 0; i < 2; ++i) {
    g_refused += profiler_begin_scope("stranger") ? 0U : 1U;
    profiler_end_scope();
  }
}

void check_strangers(TestContext &t) {
  t.check(log_register_sink(&count_warnings, nullptr), "listen to the log");
  profiler_begin_frame();
  for (int i = 0; i < 2; ++i) {
    NativeThread stranger{};
    t.check(stranger.spawn(&open_as_a_stranger, nullptr), "a thread starts");
    stranger.join();
  }
  profiler_end_frame();
  log_unregister_sink(&count_warnings, nullptr);
  t.check((g_refused.load() == 4U) && frame_entries().empty(),
          "a thread without a track is refused");
  t.check(g_warnings == 1U, "which is said once");
}

} // namespace

int main() {
  TestContext t{};
  if (!initialize_logging() || !initialize_job_system(2U)) {
    return 2;
  }
  // A profiler of its own for each case, so that each reads what it counted.
  for (void (*const check)(TestContext &) :
       {&check_graph, &check_scope_past_the_frame, &check_open_scope,
        &check_reading_mid_frame, &check_capacity, &check_full_track,
        &check_writing_while_frames_end, &check_strangers}) {
    t.check(initialize_profiler(), "start the profiler");
    check(t);
    shutdown_profiler();
  }
  shutdown_job_system();
  shutdown_logging();
  return t.finish("profiler_tracks");
}

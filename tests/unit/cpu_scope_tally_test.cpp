// Verifies how a frame's scopes become averages (cpu_scope_tally.h), with
// frames made by hand: the first frame is readable at once and each set of
// thirty after it replaces it; a scope that runs several times a frame, or
// not in every one, counts per frame; one name under two scopes is two rows,
// and a job is one row wherever it ran; the rows are listed in the order they
// start, each before those inside it; and a scope there is no row for is
// counted as dropped, and gets one once the rows of the dead are gone.

#include "cpu_scope_tally.h"

#include "../test_harness.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace engine::core;
using engine::tests::TestContext;

constexpr std::uint32_t kNone = 0xFFFFFFFFU;

ProfileEntry scope(const char *name, float startMs, float durationMs,
                   std::uint32_t parent = kNone, bool job = false) {
  ProfileEntry entry{};
  entry.name = name;
  entry.startMs = startMs;
  entry.durationMs = durationMs;
  entry.parentIndex = parent;
  entry.job = job;
  return entry;
}

const CpuScopeTime *find(const CpuTimes &times, const char *name,
                         std::uint32_t depth) {
  for (const CpuScopeTime &row : times.scopes) {
    if ((row.depth == depth) && (std::strcmp(row.name, name) == 0)) {
      return &row;
    }
  }
  return nullptr;
}

/// The names of the rows, each indented by its depth, for one comparison.
std::string listing(const CpuTimes &times) {
  std::string text;
  for (const CpuScopeTime &row : times.scopes) {
    text += std::string(row.depth, ' ') + row.name + "\n";
  }
  return text;
}

void check_averages(TestContext &t) {
  const auto tally = std::make_unique<CpuScopeTally>();
  t.check((tally->times().frames == 0U) && tally->times().scopes.empty(),
          "nothing is measured before a frame");

  const std::array<ProfileEntry, 2> first{scope("frame", 0.0F, 8.0F),
                                          scope("step", 1.0F, 4.0F, 0U)};
  tally->count_frame(first, 10.0F, 0U);
  const CpuTimes once = tally->times();
  t.check((once.frames == 1U) && (once.averageMs == 10.0F) &&
              (once.lastMs == 10.0F) && (once.scopes.size() == 2U),
          "the first frame is readable at once");

  // Half of the frames run two steps, of 1 and 3 ms, and half none.
  const std::array<ProfileEntry, 3> twoSteps{scope("frame", 0.0F, 8.0F),
                                             scope("step", 1.0F, 1.0F, 0U),
                                             scope("step", 3.0F, 3.0F, 0U)};
  const std::array<ProfileEntry, 1> noStep{scope("frame", 0.0F, 2.0F)};
  for (std::uint32_t i = 0U; i < (kCpuTimesWindow / 2U); ++i) {
    tally->count_frame(twoSteps, 9.0F, 0U);
    t.check(tally->times().frames == 1U, "a set is published whole");
    tally->count_frame(noStep, 3.0F, 1U);
  }
  const CpuTimes set = tally->times();
  t.check((set.frames == kCpuTimesWindow) && (set.averageMs == 6.0F) &&
              (set.peakMs == 9.0F) && (set.lastMs == 3.0F),
          "a set's frames are averaged, with the most and the last");
  t.check(set.dropped == (kCpuTimesWindow / 2U),
          "and what its tracks dropped is added up");
  const CpuScopeTime *const step = find(set, "step", 1U);
  t.check((step != nullptr) && (step->runs == 1.0F) &&
              (step->averageMs == 2.0F) && (step->peakMs == 4.0F) &&
              (step->longestMs == 3.0F),
          "a scope counts per frame, a frame without it as 0");
}

void check_rows(TestContext &t) {
  const auto tally = std::make_unique<CpuScopeTally>();
  // The second "wait" is inside another scope, and a "chunk" job ran on the
  // main thread inside a stage and on two workers.
  const std::array<ProfileEntry, 8> frame{
      scope("frame", 0.0F, 20.0F),
      scope("simulation", 1.0F, 8.0F, 0U),
      scope("wait", 2.0F, 5.0F, 1U),
      scope("chunk", 2.5F, 2.0F, 2U, true),
      scope("render", 10.0F, 5.0F, 0U),
      scope("wait", 11.0F, 1.0F, 4U),
      scope("chunk", 2.0F, 3.0F, kNone, true),
      scope("chunk", 2.0F, 1.0F, kNone, true)};
  tally->count_frame(frame, 20.0F, 0U);
  const CpuTimes times = tally->times();
  t.check(listing(times) == "frame\n simulation\n  wait\n render\n  wait\n"
                            "chunk\n",
          "rows start in order, each before those inside it");
  const CpuScopeTime *const chunk = find(times, "chunk", 0U);
  t.check((chunk != nullptr) && chunk->job && (chunk->runs == 3.0F) &&
              (chunk->averageMs == 6.0F) && (chunk->longestMs == 3.0F),
          "a job is one row, whichever thread ran it");
}

void check_order_follows_the_clock(TestContext &t) {
  const auto tally = std::make_unique<CpuScopeTally>();
  const std::array<ProfileEntry, 1> usual{scope("render", 5.0F, 1.0F)};
  tally->count_frame(usual, 6.0F, 0U);
  // Seen later, but it starts before the other.
  const std::array<ProfileEntry, 2> both{scope("load", 1.0F, 1.0F),
                                         scope("render", 5.0F, 1.0F)};
  for (std::uint32_t i = 0U; i < kCpuTimesWindow; ++i) {
    tally->count_frame(both, 6.0F, 0U);
  }
  t.check(listing(tally->times()) == "load\nrender\n",
          "a scope first seen later still stands where it runs");
  for (std::uint32_t i = 0U; i < kCpuTimesWindow; ++i) {
    tally->count_frame(usual, 6.0F, 0U);
  }
  t.check(listing(tally->times()) == "render\n",
          "and is gone once a set of frames is without it");
}

void check_full(TestContext &t) {
  const auto tally = std::make_unique<CpuScopeTally>();
  static std::array<std::array<char, 16>, kMaxCpuScopes + 1U> names{};
  std::vector<ProfileEntry> frame;
  for (std::size_t i = 0U; i < names.size(); ++i) {
    std::snprintf(names[i].data(), names[i].size(), "scope %zu", i);
    frame.push_back(scope(names[i].data(), static_cast<float>(i), 1.0F));
  }
  // Something inside the one there is no row for has none either.
  frame.push_back(scope("inside", 200.0F, 1.0F,
                        static_cast<std::uint32_t>(kMaxCpuScopes)));
  tally->count_frame(frame, 200.0F, 0U);
  t.check((tally->times().scopes.size() == kMaxCpuScopes) &&
              (tally->times().dropped == 2U),
          "a scope past the last row is dropped with those inside it");

  const std::array<ProfileEntry, 1> other{scope("newcomer", 0.0F, 1.0F)};
  for (std::uint32_t i = 0U; i < kCpuTimesWindow; ++i) {
    tally->count_frame(other, 1.0F, 0U);
  }
  t.check((listing(tally->times()) == "newcomer\n") &&
              (tally->times().dropped == 0U),
          "rows that filled up give way to what runs next");
}

} // namespace

int main() {
  TestContext t{};
  check_averages(t);
  check_rows(t);
  check_order_follows_the_clock(t);
  check_full(t);
  return t.finish("cpu_scope_tally");
}

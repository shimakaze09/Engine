// Verifies what a render device's GPU timer results become (GpuPassTimeline):
// each answer is credited to the pass that opened the view in the frame it is
// about, whatever other pass has the view id by then; a frame counts once all
// its answers are in, so the passes' times and the frame's cover the same
// frames; and a device that times nothing, or whole frames only, is told
// apart from one whose answers have yet to come.

#include "gpu_pass_timeline.h"

#include "../test_harness.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

namespace {

using namespace engine::renderer;
using engine::tests::TestContext;

// The device's clock in these tests: a tick is a microsecond.
constexpr std::int64_t kTicksPerSecond = 1000000;

constexpr GpuPassLabel kShadows{"game", "shadows"};
constexpr GpuPassLabel kBloom{"game", "bloom"};
constexpr GpuPassLabel kTonemap{"game", "tonemap"};

/// A span of `ms` milliseconds that begins somewhere past 0.
GpuSpan span_of(int ms) {
  return {5000, 5000 + (static_cast<std::int64_t>(ms) * 1000)};
}

std::uint8_t number(GpuPassTimeline &timeline, const GpuPassLabel &label) {
  return timeline.number_of(label).value_or(0U);
}

/// The row of `label`; one of negative times when it has none.
GpuPassTime row(const GpuTimes &times, const GpuPassLabel &label) {
  for (const GpuPassTime &time : times.passes) {
    if ((std::strcmp(time.label.view, label.view) == 0) &&
        (std::strcmp(time.label.pass, label.pass) == 0)) {
      return time;
    }
  }
  return {label, -1.0F, -1.0F, -1.0F};
}

/// A timeline that times passes, which a test drives as a device does: it
/// submits frames whose views it lists, then answers for them.
struct Device final {
  std::unique_ptr<GpuPassTimeline> timeline =
      std::make_unique<GpuPassTimeline>();

  Device() { timeline->time_passes(true); }

  /// Submits frame `frame`, whose views 0, 1, ... are opened for `labels`,
  /// and says it drew in all of them.
  void draw(std::uint32_t frame, const std::vector<GpuPassLabel> &labels) {
    std::vector<std::uint16_t> views;
    for (std::size_t i = 0U; i < labels.size(); ++i) {
      const auto view = static_cast<std::uint16_t>(i);
      timeline->open_view(view, number(*timeline, labels[i]));
      views.push_back(view);
    }
    timeline->submit(frame);
    timeline->expect(frame, views);
  }

  /// Answers for frame `frame`: `ms` for each view in turn, then `wholeMs`.
  void answer(std::uint32_t frame, const std::vector<int> &ms, int wholeMs) {
    for (std::size_t i = 0U; i < ms.size(); ++i) {
      timeline->answer_view(frame, static_cast<std::uint16_t>(i),
                            span_of(ms[i]));
    }
    timeline->answer_frame(frame, span_of(wholeMs));
    timeline->measure(kTicksPerSecond);
  }
};

/// A label keeps its number however its text is spelled out in memory, the
/// frame's own is 0, and a full table gives no number at all.
void check_labels(TestContext &t) {
  auto timeline = std::make_unique<GpuPassTimeline>();
  t.check(timeline->number_of(GpuPassLabel{}) == 0U, "the frame's own is 0");
  const std::uint8_t shadows = number(*timeline, kShadows);
  t.check(shadows != 0U, "a new label gets a number of its own");
  const char view[] = "game";
  const char pass[] = "shadows";
  t.check(timeline->number_of({view, pass}) == shadows,
          "the same text is the same label");
  t.check(number(*timeline, kBloom) != shadows,
          "another text is another label");
  t.check(std::strcmp(timeline->label(shadows).pass, "shadows") == 0,
          "a number leads back to its label");

  std::vector<std::array<char, 8>> names(kMaxGpuPassLabels);
  std::size_t given = 0U;
  for (std::size_t i = 0U; i < names.size(); ++i) {
    std::snprintf(names[i].data(), names[i].size(), "p%zu", i);
    given +=
        timeline->number_of({"many", names[i].data()}).has_value() ? 1U : 0U;
  }
  t.check(given == (kMaxGpuPassLabels - 3U),
          "the table holds as many labels as it says, the frame's own counted");
  t.check(!timeline->number_of({"one", "more"}).has_value(),
          "a full table gives no number");
  t.check(timeline->number_of(kShadows) == shadows,
          "a full table still knows the labels it has");
}

/// The same view id serves another pass in each frame, and the answers come
/// two frames later: each is credited to the pass of its own frame.
void check_answers_follow_their_frame(TestContext &t) {
  Device device;
  device.draw(1U, {kShadows, kBloom, kTonemap});
  device.draw(2U, {kBloom, kTonemap});
  device.answer(1U, {4, 2, 1}, 8);
  GpuTimes times = device.timeline->times();
  t.check(times.state == GpuTimesState::Measured,
          "one whole frame is measured");
  t.check(times.passes.size() == 3U, "each pass has a row");
  t.check((times.frames == 1U) && (times.frame.lastMs == 8.0F),
          "the whole frame is measured with its passes");
  t.check((times.passes[0].lastMs == 4.0F) &&
              (times.passes[1].lastMs == 2.0F) &&
              (times.passes[2].lastMs == 1.0F),
          "the rows keep the order the passes ran in");
  device.answer(2U, {3, 5}, 9);
  times = device.timeline->times();
  t.check(row(times, kBloom).lastMs == 3.0F,
          "view 0 was the bloom's in frame 2, though the shadows' in frame 1");
  t.check(row(times, kTonemap).lastMs == 5.0F, "view 1 was the tonemap's");
  t.check(row(times, kShadows).lastMs == 0.0F,
          "a pass that did not run in the newest frame took no time in it");
}

/// Every view opened under one label adds to its one row.
void check_views_of_one_label_add_up(TestContext &t) {
  Device device;
  device.draw(1U, {kShadows, kShadows, kBloom, kShadows});
  device.answer(1U, {1, 2, 7, 4}, 20);
  const GpuTimes times = device.timeline->times();
  t.check(times.passes.size() == 2U, "two labels, two rows");
  t.check(row(times, kShadows).lastMs == 7.0F,
          "the shadows' three views add up");
  t.check(row(times, kBloom).lastMs == 7.0F, "the bloom's one is its own");
}

/// A frame counts only when every view it drew in has answered, however long
/// that takes, and one that never does is dropped whole.
void check_only_whole_frames_count(TestContext &t) {
  Device device;
  device.draw(1U, {kShadows, kBloom, kTonemap});
  device.answer(1U, {4, 2}, 8);
  t.check(device.timeline->times().state == GpuTimesState::Waiting,
          "a frame with a view still to answer is not measured");
  t.check(device.timeline->times().frames == 0U, "nor is its whole");
  device.draw(2U, {kShadows});
  device.answer(2U, {3}, 6);
  t.check(device.timeline->times().frame.lastMs == 6.0F, "a later frame is");
  // Frame 3 uses view 2 again, and the device answers with frame 1's time.
  device.draw(3U, {kShadows, kBloom, kTonemap});
  device.timeline->answer_view(1U, 2U, span_of(1));
  device.timeline->measure(kTicksPerSecond);
  t.check(device.timeline->times().frame.lastMs == 6.0F,
          "an older frame measured late is not the newest");
  t.check(row(device.timeline->times(), kShadows).lastMs == 3.0F,
          "nor are its passes");

  // Frames past the ring's depth push out one that never answers.
  for (std::uint32_t frame = 4U; frame < 4U + kTimedFramesInFlight; ++frame) {
    device.draw(frame, {kShadows});
  }
  device.answer(3U, {50, 50, 50}, 200);
  t.check(device.timeline->times().frame.lastMs == 6.0F,
          "an answer for a frame no longer waited for changes nothing");
}

/// Averages and peaks cover a window of frames, in which a pass that did not
/// run counts as 0, so the rows' averages add up to the frame's.
void check_averages(TestContext &t) {
  Device device;
  device.draw(1U, {kShadows, kBloom});
  device.answer(1U, {1, 1}, 2);
  t.check(device.timeline->times().frames == 1U,
          "the first frame shows at once");
  std::uint32_t frame = 2U;
  for (std::uint32_t i = 0U; i < kGpuTimesWindow; ++i, ++frame) {
    // The shadows run in one frame of three, and take 6 ms.
    if ((i % 3U) == 0U) {
      device.draw(frame, {kShadows, kBloom});
      device.answer(frame, {6, 1}, 7);
    } else {
      device.draw(frame, {kBloom});
      device.answer(frame, {1}, 1);
    }
  }
  const GpuTimes times = device.timeline->times();
  t.check(times.frames == kGpuTimesWindow, "then a window of frames at a time");
  const GpuPassTime shadows = row(times, kShadows);
  const GpuPassTime bloom = row(times, kBloom);
  // Whole milliseconds, and a window of 30: the sums are exact.
  t.check((shadows.averageMs == 2.0F) && (shadows.peakMs == 6.0F),
          "6 ms in one frame of three averages 2 ms");
  t.check((bloom.averageMs == 1.0F) && (bloom.peakMs == 1.0F),
          "the bloom ran in every frame");
  t.check((times.frame.averageMs == 3.0F) && (times.frame.peakMs == 7.0F),
          "the passes' averages add up to the frame's");
}

/// Answers that are no measurement, that repeat, or that come for a slot
/// recycled since are ignored, and so is a device that has no clock yet.
void check_bad_answers(TestContext &t) {
  Device device;
  device.draw(1U, {kShadows});
  device.timeline->answer_view(1U, 0U, GpuSpan{0, 0});
  device.timeline->answer_view(1U, 0U, GpuSpan{9000, 5000});
  device.timeline->answer_view(1U, kTimedViews, span_of(1));
  device.timeline->answer_frame(1U, GpuSpan{0, 0});
  device.timeline->measure(kTicksPerSecond);
  t.check(device.timeline->times().state == GpuTimesState::Waiting,
          "an empty or a backward span is no answer");
  device.timeline->answer_view(1U, 0U, span_of(4));
  device.timeline->answer_view(1U, 0U, span_of(4));
  device.timeline->answer_frame(1U, span_of(5));
  device.timeline->measure(0);
  t.check(device.timeline->times().frames == 0U,
          "ticks mean nothing before the device knows its rate");
  device.timeline->measure(kTicksPerSecond);
  t.check(row(device.timeline->times(), kShadows).lastMs == 4.0F,
          "an answer given twice counts once");
  // The device keeps handing back its newest answer until it has another.
  device.timeline->answer_view(1U, 0U, span_of(40));
  device.timeline->answer_frame(1U, span_of(50));
  device.timeline->measure(kTicksPerSecond);
  t.check((device.timeline->times().frame.lastMs == 5.0F) &&
              (row(device.timeline->times(), kShadows).lastMs == 4.0F),
          "a frame is measured once");
}

/// Off, the timeline times whole frames alone; turning the passes on or off
/// forgets the frames in flight and what was measured.
void check_switch(TestContext &t) {
  Device device;
  device.timeline->time_passes(false);
  t.check(device.timeline->times().state == GpuTimesState::Off, "off");
  device.timeline->open_view(0U, number(*device.timeline, kShadows));
  device.timeline->submit(1U);
  device.timeline->expect(1U, {});
  device.answer(1U, {}, 9);
  GpuTimes times = device.timeline->times();
  t.check((times.state == GpuTimesState::Off) && times.passes.empty(),
          "no pass is timed while they are off");
  t.check((times.frames == 1U) && (times.frame.lastMs == 9.0F),
          "the whole frame still is");

  device.timeline->time_passes(true);
  t.check((device.timeline->times().state == GpuTimesState::Waiting) &&
              (device.timeline->times().frames == 0U),
          "turned on, it starts over");
  device.draw(2U, {kShadows});
  device.timeline->time_passes(false);
  device.timeline->time_passes(true);
  device.answer(2U, {3}, 4);
  t.check(device.timeline->times().frames == 0U,
          "a frame in flight across the switch is dropped");
  device.draw(3U, {kShadows});
  device.answer(3U, {3}, 4);
  t.check(device.timeline->times().state == GpuTimesState::Measured,
          "the next one is measured");
}

/// A device that never answers for a pass is told apart from one that has
/// not yet, and counts as supported again the moment it does.
void check_unsupported(TestContext &t) {
  Device device;
  std::uint32_t frame = 1U;
  for (; frame < kUnansweredFrameLimit; ++frame) {
    device.draw(frame, {kShadows});
  }
  t.check(device.timeline->times().state == GpuTimesState::Waiting,
          "answers may take a few frames");
  device.draw(frame, {kShadows});
  t.check(device.timeline->times().state == GpuTimesState::Unsupported,
          "a device that let that many pass times none");
  device.answer(frame, {2}, 3);
  t.check(device.timeline->times().state == GpuTimesState::Measured,
          "one that answers after all does");
}

/// A device that times whole frames only and cannot say which, as Metal's
/// does, still measures them, each once, and no passes; what it says of its
/// views, a whole frame's span under view 0's id, is not taken for a pass's.
void check_unnamed_frames(TestContext &t) {
  Device device;
  const auto next = [&device](std::uint32_t frame, GpuSpan span) {
    device.draw(frame, {kShadows, kBloom});
    device.timeline->answer_view(0U, 0U, span);
    device.timeline->answer_frame(0U, span);
    device.timeline->measure(kTicksPerSecond);
  };
  next(1U, {1000, 3000});
  t.check(device.timeline->times().frames == 0U,
          "the first may be the device's own frame, drawn as it started");
  next(2U, {4000, 9000});
  t.check((device.timeline->times().frames == 1U) &&
              (device.timeline->times().frame.lastMs == 5.0F),
          "the next is a frame of the engine's");
  next(3U, {4000, 9000});
  next(4U, {10000, 14000});
  t.check(device.timeline->times().frame.lastMs == 4.0F,
          "each new span is one");
  std::uint32_t frame = 5U;
  for (; frame <= kUnansweredFrameLimit; ++frame) {
    next(frame, {10000, 14000});
  }
  const GpuTimes times = device.timeline->times();
  t.check((times.state == GpuTimesState::Unsupported) && times.passes.empty(),
          "no pass was timed");
  t.check((times.frames == 1U) && (times.frame.peakMs == 5.0F),
          "a span handed back again is not another frame");
}

} // namespace

/// Runs this executable or test program.
int main() {
  TestContext t;
  check_labels(t);
  check_answers_follow_their_frame(t);
  check_views_of_one_label_add_up(t);
  check_only_whole_frames_count(t);
  check_averages(t);
  check_bad_answers(t);
  check_switch(t);
  check_unsupported(t);
  check_unnamed_frames(t);
  return t.finish("engine_unit_gpu_pass_timeline");
}

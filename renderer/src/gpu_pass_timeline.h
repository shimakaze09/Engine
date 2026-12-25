// Turns the GPU times a render device reports for its views into times for
// the passes that opened them. A device answers for a frame some frames
// after it was submitted, view by view and not always all at once, and view
// ids are dealt out anew each frame: the id that was the bloom's in one is
// the tonemap's in the next. So the timeline keeps what each view of the
// last few frames was opened for, credits each answer to the frame it is
// about, and measures a frame once every view it drew in has answered. It
// names no graphics API: the device feeds it numbers, and a test can feed it
// any device's. Render thread only; allocates nothing.

#pragma once

#include "engine/renderer/gpu_times.h"

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace engine::renderer {

/// Views one frame may hold.
inline constexpr std::size_t kTimedViews = 256U;
/// Labels one run may use, the first of them the frame's own, which is
/// GpuPassLabel's default.
inline constexpr std::size_t kMaxGpuPassLabels = 128U;
/// Submitted frames that may wait for their answers at once.
inline constexpr std::size_t kTimedFramesInFlight = 8U;
/// Frames one set of averages covers: half a second at 60 a second, so the
/// numbers stand still long enough to read.
inline constexpr std::uint32_t kGpuTimesWindow = 30U;
/// Frames a device may leave its pass timers unanswered before they count
/// as unsupported; one that has them answers within three or four.
inline constexpr std::uint32_t kUnansweredFrameLimit = 16U;

/// When a device began and ended a view or a frame, in its own ticks; both
/// 0 is no answer, and so is an end before its begin.
struct GpuSpan final {
  std::int64_t begin = 0;
  std::int64_t end = 0;
};

/// Owns the labels, the frames in flight and the averages of one device.
class GpuPassTimeline final {
public:
  /// The number of `label`, given to it the first time its text is seen: 0
  /// is the frame's own. None once kMaxGpuPassLabels are taken.
  std::optional<std::uint8_t> number_of(const GpuPassLabel &label) noexcept;
  /// The label numbered `number` by number_of; the frame's own for a number
  /// it never gave out.
  const GpuPassLabel &label(std::uint8_t number) const noexcept;

  /// Starts timing passes with the frame being recorded, or stops; either
  /// way what was measured before is forgotten. Whole frames are timed
  /// throughout.
  void time_passes(bool on) noexcept;
  bool times_passes() const noexcept { return m_timesPasses; }

  /// `view` of the frame being recorded is opened for label `number`.
  void open_view(std::uint16_t view, std::uint8_t number) noexcept;
  /// The device submitted the frame being recorded as `frame`, a number that
  /// grows by one a frame; recording starts afresh.
  void submit(std::uint32_t frame) noexcept;

  /// Frame `frame` drew in `views` and no others, so their times are due.
  void expect(std::uint32_t frame,
              std::span<const std::uint16_t> views) noexcept;
  /// The device's time for `view` of frame `frame`. No answer, one already
  /// given, and one for a frame no longer waited for change nothing; nor
  /// does one for frame 0, which is no frame's number but what a device
  /// says that cannot tell which it timed.
  void answer_view(std::uint32_t frame, std::uint16_t view,
                   GpuSpan span) noexcept;
  /// The device's time for the whole of `frame`, as answer_view, but that
  /// each new span for frame 0 counts as a frame of no passes.
  void answer_frame(std::uint32_t frame, GpuSpan span) noexcept;
  /// Measures the frames whose answers are all in, oldest first, by a clock
  /// of `ticksPerSecond`; nothing while the device does not know its rate.
  void measure(std::int64_t ticksPerSecond) noexcept;

  /// What was measured; `passes` is valid until the next measure.
  GpuTimes times() const noexcept;

private:
  /// A submitted frame waiting for its answers.
  struct Frame final {
    std::uint32_t number = 0U;
    bool waiting = false;
    bool expected = false; ///< `due` is known.
    bool answered = false; ///< `whole` is known.
    std::int64_t whole = 0;
    std::array<std::uint8_t, kTimedViews> labels{};
    std::bitset<kTimedViews> due{};
    std::bitset<kTimedViews> given{};
    std::array<std::int64_t, kMaxGpuPassLabels> ticks{};
  };
  /// One label's times over the frames measured since the last publish.
  struct Tally final {
    double totalMs = 0.0;
    float peakMs = 0.0F;
    bool ran = false;
    std::uint16_t firstView = 0U; ///< In the last frame it ran in.
  };

  Frame *waiting_frame(std::uint32_t number) noexcept;
  Frame *oldest_answered_frame() noexcept;
  void measure_frame(const Frame &frame, double msPerTick) noexcept;
  void count_whole(float ms) noexcept;
  void publish() noexcept;

  std::array<GpuPassLabel, kMaxGpuPassLabels> m_labels{};
  std::size_t m_labelCount = 1U;
  std::array<std::uint8_t, kTimedViews> m_recording{};
  std::array<Frame, kTimedFramesInFlight> m_frames{};
  /// The last span a device gave without naming its frame, and whether it
  /// still has to be measured.
  GpuSpan m_unnamedSpan{};
  bool m_unnamedWaiting = false;

  bool m_timesPasses = false;
  bool m_passAnswered = false;
  std::uint32_t m_submitted = 0U; ///< Since time_passes last changed.

  std::uint32_t m_newestFrame = 0U;
  std::array<float, kMaxGpuPassLabels> m_lastMs{};
  std::array<Tally, kMaxGpuPassLabels> m_tallies{};
  Tally m_wholeTally{};
  std::uint32_t m_tallied = 0U;

  std::array<GpuPassTime, kMaxGpuPassLabels> m_rows{};
  std::array<std::uint8_t, kMaxGpuPassLabels> m_rowLabels{};
  std::size_t m_rowCount = 0U;
  GpuPassTime m_whole{};
  std::uint32_t m_published = 0U;
};

} // namespace engine::renderer

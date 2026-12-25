// Implements matching a device's GPU times to the frames and passes they are
// about, and averaging them (gpu_pass_timeline.h).

#include "gpu_pass_timeline.h"

#include <algorithm>
#include <cstring>

namespace engine::renderer {

namespace {

bool is_answer(GpuSpan span) noexcept {
  return ((span.begin != 0) || (span.end != 0)) && (span.end >= span.begin);
}

bool same_text(const char *a, const char *b) noexcept {
  return (a == b) || (std::strcmp(a, b) == 0);
}

} // namespace

std::optional<std::uint8_t>
GpuPassTimeline::number_of(const GpuPassLabel &label) noexcept {
  for (std::size_t i = 0U; i < m_labelCount; ++i) {
    if (same_text(m_labels[i].view, label.view) &&
        same_text(m_labels[i].pass, label.pass)) {
      return static_cast<std::uint8_t>(i);
    }
  }
  if (m_labelCount >= kMaxGpuPassLabels) {
    return std::nullopt;
  }
  m_labels[m_labelCount] = label;
  return static_cast<std::uint8_t>(m_labelCount++);
}

const GpuPassLabel &GpuPassTimeline::label(std::uint8_t number) const noexcept {
  return m_labels[(number < m_labelCount) ? number : 0U];
}

void GpuPassTimeline::time_passes(bool on) noexcept {
  if (on == m_timesPasses) {
    return;
  }
  m_timesPasses = on;
  m_passAnswered = false;
  m_submitted = 0U;
  // A frame submitted under the other setting has times for all its passes
  // or for none, and either would be wrong in the averages from here on.
  for (Frame &frame : m_frames) {
    frame.waiting = false;
  }
  m_lastMs.fill(0.0F);
  m_tallies.fill(Tally{});
  m_wholeTally = Tally{};
  m_tallied = 0U;
  m_rowCount = 0U;
  m_whole = GpuPassTime{};
  m_published = 0U;
}

void GpuPassTimeline::open_view(std::uint16_t view,
                                std::uint8_t number) noexcept {
  if (view < kTimedViews) {
    m_recording[view] = number;
  }
}

void GpuPassTimeline::submit(std::uint32_t frame) noexcept {
  Frame &slot = m_frames[frame % kTimedFramesInFlight];
  slot = Frame{};
  slot.number = frame;
  slot.waiting = true;
  slot.labels = m_recording;
  m_recording.fill(0U);
  ++m_submitted;
}

GpuPassTimeline::Frame *
GpuPassTimeline::waiting_frame(std::uint32_t number) noexcept {
  Frame &slot = m_frames[number % kTimedFramesInFlight];
  return (slot.waiting && (slot.number == number)) ? &slot : nullptr;
}

void GpuPassTimeline::expect(std::uint32_t frame,
                             std::span<const std::uint16_t> views) noexcept {
  Frame *const waiting = waiting_frame(frame);
  if (waiting == nullptr) {
    return;
  }
  waiting->expected = true;
  for (const std::uint16_t view : views) {
    if (view < kTimedViews) {
      waiting->due[view] = true;
    }
  }
}

void GpuPassTimeline::answer_view(std::uint32_t frame, std::uint16_t view,
                                  GpuSpan span) noexcept {
  if (!is_answer(span) || (frame == 0U) || (view >= kTimedViews)) {
    return;
  }
  m_passAnswered = true;
  Frame *const waiting = waiting_frame(frame);
  if ((waiting == nullptr) || waiting->given[view]) {
    return;
  }
  waiting->given[view] = true;
  waiting->ticks[waiting->labels[view]] += span.end - span.begin;
}

void GpuPassTimeline::answer_frame(std::uint32_t frame, GpuSpan span) noexcept {
  if (!is_answer(span)) {
    return;
  }
  if (Frame *const waiting = waiting_frame(frame); waiting != nullptr) {
    waiting->answered = true;
    waiting->whole = span.end - span.begin;
    return;
  }
  if ((frame != 0U) || ((span.begin == m_unnamedSpan.begin) &&
                        (span.end == m_unnamedSpan.end))) {
    return;
  }
  // The first is let go: a device that does name its frames may have drawn
  // one of its own as it started, frame 0, and answers for it once.
  m_unnamedWaiting = is_answer(m_unnamedSpan);
  m_unnamedSpan = span;
}

GpuPassTimeline::Frame *GpuPassTimeline::oldest_answered_frame() noexcept {
  Frame *oldest = nullptr;
  for (Frame &frame : m_frames) {
    const bool whole = frame.waiting && frame.expected && frame.answered &&
                       (frame.due & ~frame.given).none();
    if (whole && ((oldest == nullptr) || (frame.number < oldest->number))) {
      oldest = &frame;
    }
  }
  return oldest;
}

void GpuPassTimeline::count_whole(float ms) noexcept {
  m_wholeTally.totalMs += static_cast<double>(ms);
  m_wholeTally.peakMs = std::max(m_wholeTally.peakMs, ms);
  m_whole.lastMs = ms;
  ++m_tallied;
}

void GpuPassTimeline::measure_frame(const Frame &frame,
                                    double msPerTick) noexcept {
  std::bitset<kMaxGpuPassLabels> ran{};
  for (std::size_t view = 0U; view < kTimedViews; ++view) {
    const std::uint8_t number = frame.labels[view];
    if (frame.due[view] && !ran[number]) {
      ran[number] = true;
      m_tallies[number].ran = true;
      m_tallies[number].firstView = static_cast<std::uint16_t>(view);
    }
  }
  // A frame whose last views the device answered for late can come after a
  // newer one: it counts, but is not the newest.
  const bool newest = frame.number > m_newestFrame;
  for (std::size_t i = 0U; i < m_labelCount; ++i) {
    const double ms = static_cast<double>(frame.ticks[i]) * msPerTick;
    m_tallies[i].totalMs += ms;
    m_tallies[i].peakMs = std::max(m_tallies[i].peakMs, static_cast<float>(ms));
    m_lastMs[i] = newest ? static_cast<float>(ms) : m_lastMs[i];
  }
  const float newestMs = m_whole.lastMs;
  count_whole(static_cast<float>(static_cast<double>(frame.whole) * msPerTick));
  if (newest) {
    m_newestFrame = frame.number;
  } else {
    m_whole.lastMs = newestMs;
  }
}

void GpuPassTimeline::measure(std::int64_t ticksPerSecond) noexcept {
  if (ticksPerSecond <= 0) {
    return;
  }
  const double msPerTick = 1000.0 / static_cast<double>(ticksPerSecond);
  while (Frame *const frame = oldest_answered_frame()) {
    measure_frame(*frame, msPerTick);
    frame->waiting = false;
    const bool firstPasses = (m_rowCount == 0U) && frame->due.any();
    if (firstPasses || (m_published == 0U) || (m_tallied >= kGpuTimesWindow)) {
      publish();
    }
  }
  if (m_unnamedWaiting) {
    m_unnamedWaiting = false;
    count_whole(static_cast<float>(
        static_cast<double>(m_unnamedSpan.end - m_unnamedSpan.begin) *
        msPerTick));
    if ((m_published == 0U) || (m_tallied >= kGpuTimesWindow)) {
      publish();
    }
  }
  for (std::size_t row = 0U; row < m_rowCount; ++row) {
    m_rows[row].lastMs = m_lastMs[m_rowLabels[row]];
  }
}

void GpuPassTimeline::publish() noexcept {
  const auto averaged = [this](const GpuPassLabel &label, const Tally &tally) {
    GpuPassTime time{};
    time.label = label;
    time.averageMs =
        static_cast<float>(tally.totalMs / static_cast<double>(m_tallied));
    time.peakMs = tally.peakMs;
    return time;
  };
  m_rowCount = 0U;
  for (std::size_t i = 0U; i < m_labelCount; ++i) {
    if (m_tallies[i].ran) {
      m_rowLabels[m_rowCount++] = static_cast<std::uint8_t>(i);
    }
  }
  std::sort(m_rowLabels.begin(),
            m_rowLabels.begin() + static_cast<std::ptrdiff_t>(m_rowCount),
            [this](std::uint8_t a, std::uint8_t b) {
              const std::uint16_t firstA = m_tallies[a].firstView;
              const std::uint16_t firstB = m_tallies[b].firstView;
              return (firstA != firstB) ? (firstA < firstB) : (a < b);
            });
  for (std::size_t row = 0U; row < m_rowCount; ++row) {
    const std::uint8_t number = m_rowLabels[row];
    m_rows[row] = averaged(m_labels[number], m_tallies[number]);
  }
  const float lastMs = m_whole.lastMs;
  m_whole = averaged({"frame", "whole"}, m_wholeTally);
  m_whole.lastMs = lastMs;
  m_published = m_tallied;
  m_tallies.fill(Tally{});
  m_wholeTally = Tally{};
  m_tallied = 0U;
}

GpuTimes GpuPassTimeline::times() const noexcept {
  GpuTimes out{};
  if (!m_timesPasses) {
    out.state = GpuTimesState::Off;
  } else if (m_rowCount > 0U) {
    out.state = GpuTimesState::Measured;
  } else if (!m_passAnswered && (m_submitted >= kUnansweredFrameLimit)) {
    out.state = GpuTimesState::Unsupported;
  } else {
    out.state = GpuTimesState::Waiting;
  }
  out.frames = m_published;
  out.frame = m_whole;
  out.passes = {m_rows.data(), m_rowCount};
  return out;
}

} // namespace engine::renderer

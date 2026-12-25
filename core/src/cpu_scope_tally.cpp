// Implements adding up and averaging a frame's scopes (cpu_scope_tally.h).

#include "cpu_scope_tally.h"

#include <algorithm>
#include <cstring>

namespace engine::core {

namespace {

bool same_text(const char *a, const char *b) noexcept {
  return (a == b) || (std::strcmp(a, b) == 0);
}

const char *name_of(const ProfileEntry &entry) noexcept {
  return (entry.name != nullptr) ? entry.name : "unnamed";
}

} // namespace

CpuScopeTally::RowIndex CpuScopeTally::row_of(const ProfileEntry &entry,
                                              RowIndex parent) noexcept {
  RowIndex &first =
      (parent == kNoRow) ? m_firstRoot : m_rows[parent].firstChild;
  for (RowIndex i = first; i != kNoRow; i = m_rows[i].nextSibling) {
    if ((m_rows[i].job == entry.job) &&
        same_text(m_rows[i].name, name_of(entry))) {
      return i;
    }
  }
  if (m_rowCount >= m_rows.size()) {
    return kNoRow;
  }
  const auto added = static_cast<RowIndex>(m_rowCount++);
  Row &row = m_rows[added];
  row = Row{};
  row.name = name_of(entry);
  row.job = entry.job;
  row.nextSibling = first;
  first = added;
  return added;
}

void CpuScopeTally::count_frame(std::span<const ProfileEntry> entries,
                                float frameMs, std::uint32_t dropped) noexcept {
  m_dropped += dropped;
  const std::size_t count = std::min(entries.size(), m_rowOf.size());
  for (std::size_t i = 0U; i < count; ++i) {
    const ProfileEntry &entry = entries[i];
    const bool ownRow = entry.job || (entry.parentIndex >= i);
    const RowIndex parent = ownRow ? kNoRow : m_rowOf[entry.parentIndex];
    const RowIndex index =
        (ownRow || (parent != kNoRow)) ? row_of(entry, parent) : kNoRow;
    m_rowOf[i] = index;
    if (index == kNoRow) {
      ++m_dropped;
      continue;
    }
    Row &row = m_rows[index];
    row.startMs = (row.frameRuns == 0U) ? entry.startMs
                                        : std::min(row.startMs, entry.startMs);
    ++row.frameRuns;
    row.frameMs += entry.durationMs;
    row.longestMs = std::max(row.longestMs, entry.durationMs);
  }
  close_frame(frameMs);
  if ((m_times.frames == 0U) || (m_frames >= kCpuTimesWindow)) {
    publish();
  }
}

void CpuScopeTally::close_frame(float frameMs) noexcept {
  for (std::size_t i = 0U; i < m_rowCount; ++i) {
    Row &row = m_rows[i];
    row.totalMs += static_cast<double>(row.frameMs);
    row.peakMs = std::max(row.peakMs, row.frameMs);
    row.runs += row.frameRuns;
    row.frameMs = 0.0F;
    row.frameRuns = 0U;
  }
  ++m_frames;
  m_totalMs += static_cast<double>(frameMs);
  m_peakMs = std::max(m_peakMs, frameMs);
  m_times.lastMs = frameMs;
}

void CpuScopeTally::publish() noexcept {
  const double frames = static_cast<double>(m_frames);
  m_publishedCount = 0U;
  publish_rows(m_firstRoot, 0U);
  m_times.frames = m_frames;
  m_times.averageMs = static_cast<float>(m_totalMs / frames);
  m_times.peakMs = m_peakMs;
  m_times.dropped = m_dropped;
  m_times.scopes = {m_published.data(), m_publishedCount};
  start_over();
}

CpuScopeTally::RowIndex
CpuScopeTally::next_started(RowIndex first, RowIndex after) const noexcept {
  const auto starts_before = [this](RowIndex a, RowIndex b) noexcept {
    const float startA = m_rows[a].startMs;
    const float startB = m_rows[b].startMs;
    return (startA != startB) ? (startA < startB) : (a < b);
  };
  RowIndex next = kNoRow;
  for (RowIndex i = first; i != kNoRow; i = m_rows[i].nextSibling) {
    const bool later = (after == kNoRow) || starts_before(after, i);
    if (later && ((next == kNoRow) || starts_before(i, next))) {
      next = i;
    }
  }
  return next;
}

void CpuScopeTally::publish_rows(RowIndex first, std::uint32_t depth) noexcept {
  const double frames = static_cast<double>(m_frames);
  for (RowIndex i = next_started(first, kNoRow); i != kNoRow;
       i = next_started(first, i)) {
    const Row &row = m_rows[i];
    if (row.runs == 0U) {
      continue;
    }
    CpuScopeTime &time = m_published[m_publishedCount++];
    time.name = row.name;
    time.depth = depth;
    time.job = row.job;
    time.runs = static_cast<float>(static_cast<double>(row.runs) / frames);
    time.averageMs = static_cast<float>(row.totalMs / frames);
    time.peakMs = row.peakMs;
    time.longestMs = row.longestMs;
    publish_rows(row.firstChild, depth + 1U);
  }
}

void CpuScopeTally::start_over() noexcept {
  // Rows are kept from set to set, so that a scope is not looked up anew each
  // time; once they run out, those of scopes that no longer run have to go.
  if (m_rowCount >= m_rows.size()) {
    m_rowCount = 0U;
    m_firstRoot = kNoRow;
  }
  for (std::size_t i = 0U; i < m_rowCount; ++i) {
    m_rows[i].totalMs = 0.0;
    m_rows[i].peakMs = 0.0F;
    m_rows[i].longestMs = 0.0F;
    m_rows[i].runs = 0U;
  }
  m_frames = 0U;
  m_dropped = 0U;
  m_totalMs = 0.0;
  m_peakMs = 0.0F;
}

CpuTimes CpuScopeTally::times() const noexcept { return m_times; }

} // namespace engine::core

// Keeps the most recent log lines in a fixed ring, numbered in the order
// they were logged, so an agent can mark a point and read back exactly
// what the engine logged after it (decision 0027): run a command, then
// read its warnings and errors rather than scrape a terminal. Lines on the
// "console" channel are left out: they are the console's own traffic,
// which a caller already has as each command's output.

#pragma once

#include "engine/core/logging.h"

#include <cstddef>
#include <cstdint>

namespace engine::core {

/// Lines the journal holds; an older line is dropped, and counted, when a
/// newer one needs its slot.
inline constexpr std::size_t kLogJournalCapacity = 512U;

/// One kept line. Channel and text are cut to fit, as display text.
struct LogJournalLine final {
  std::uint64_t sequence = 0U;
  LogLevel level = LogLevel::Info;
  char channel[32] = {};
  char text[256] = {};
};

/// What one read returned.
struct LogJournalRead final {
  /// Lines written to the caller's array, oldest first.
  std::size_t count = 0U;
  /// Lines logged after the mark that the ring no longer held.
  std::uint64_t dropped = 0U;
  /// The mark to read from next: one past the last line returned, or the
  /// next line's number when every kept line was returned.
  std::uint64_t next = 0U;
};

/// Starts keeping lines, through a log sink. True when it is keeping them,
/// a journal already started included; false when the sink table is full.
/// Main thread.
bool start_log_journal() noexcept;
/// Stops keeping lines and forgets them. Main thread.
void stop_log_journal() noexcept;
/// Whether the journal is keeping lines.
bool log_journal_active() noexcept;

/// The number the next kept line will carry: a mark to read from. Any
/// thread.
std::uint64_t log_journal_mark() noexcept;

/// Copies up to `capacity` kept lines numbered `since` or later into
/// `out`, oldest first. Any thread; allocates nothing.
LogJournalRead read_log_journal(std::uint64_t since, LogJournalLine *out,
                                std::size_t capacity) noexcept;

/// Registers log_mark and log_since, the journal's console commands, so
/// the MCP server offers them as tools, and stops any journal a previous
/// run left: the first log_mark starts one. A command already registered
/// keeps its registration. Main thread.
void register_log_journal_commands() noexcept;

} // namespace engine::core

// Keeps the log journal's ring, fed by a log sink, and implements its
// log_mark and log_since console commands.

#include "engine/core/log_journal.h"

#include "engine/core/console.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace engine::core {

namespace {

struct Journal final {
  std::mutex mutex;
  std::array<LogJournalLine, kLogJournalCapacity> lines =
      std::array<LogJournalLine, kLogJournalCapacity>();
  /// The number the next kept line gets; lines[n % capacity] holds line n
  /// while n is within the last kLogJournalCapacity.
  std::uint64_t next = 0U;
  bool active = false;
};

Journal g_journal;

/// Log sink: keeps every line but the console's own.
void keep_line(LogLevel level, const char *channel, const char *message,
               void *) noexcept {
  if ((channel == nullptr) || (std::strcmp(channel, "console") == 0)) {
    return;
  }
  const std::lock_guard<std::mutex> lock(g_journal.mutex);
  LogJournalLine &line = g_journal.lines[g_journal.next % kLogJournalCapacity];
  line.sequence = g_journal.next;
  line.level = level;
  std::snprintf(line.channel, sizeof(line.channel), "%s", channel);
  std::snprintf(line.text, sizeof(line.text), "%s",
                (message != nullptr) ? message : "");
  ++g_journal.next;
}

constexpr ConsoleCommandSpec kMarkSpec{
    "log_mark",
    "Mark the log here; log_since reads what is logged after the mark",
    nullptr,
    0U,
    ConsoleValueType::Integer,
    "The mark: the number the next log line will carry",
    false};

constexpr ConsoleArg kSinceArgs[] = {
    {"mark", ConsoleValueType::Integer, true,
     "A mark from log_mark, or the next mark a log_since returned", true, 0.0,
     2147483647.0},
    {"max", ConsoleValueType::Integer, false,
     "Most lines to return (64 when left out)", true, 1.0,
     static_cast<double>(kLogJournalCapacity)},
};
constexpr ConsoleCommandSpec kSinceSpec{
    "log_since",
    "Print the log lines logged since a mark, the console's own left out",
    kSinceArgs,
    2U,
    ConsoleValueType::Integer,
    "The mark to read from next",
    false};

void cmd_log_mark(const char *const *, int, void *) noexcept {
  if (!start_log_journal()) {
    console_fail("log_mark: the log has no room for the journal's sink");
    return;
  }
  console_return_integer(static_cast<std::int64_t>(log_journal_mark()));
}

void cmd_log_since(const char *const *args, int argCount, void *) noexcept {
  if (!log_journal_active()) {
    console_fail("log_since: no mark was taken; call log_mark first");
    return;
  }
  // The console checked both against the spec's ranges already.
  const auto since =
      static_cast<std::uint64_t>(std::strtoull(args[1], nullptr, 10));
  const std::size_t max =
      (argCount > 2) ? static_cast<std::size_t>(std::strtoul(args[2], nullptr, 10))
                     : 64U;
  static std::array<LogJournalLine, kLogJournalCapacity> lines =
      std::array<LogJournalLine, kLogJournalCapacity>();
  const LogJournalRead read = read_log_journal(since, lines.data(), max);
  char text[320] = {};
  if (read.dropped > 0U) {
    std::snprintf(text, sizeof(text), "(%llu lines dropped before these)",
                  static_cast<unsigned long long>(read.dropped));
    console_print(text);
  }
  for (std::size_t i = 0U; i < read.count; ++i) {
    std::snprintf(text, sizeof(text), "[%s][%s] %s",
                  log_level_to_string(lines[i].level), lines[i].channel,
                  lines[i].text);
    console_print(text);
  }
  console_return_integer(static_cast<std::int64_t>(read.next));
}

} // namespace

bool start_log_journal() noexcept {
  if (g_journal.active) {
    return true;
  }
  if (!log_register_sink(&keep_line, nullptr)) {
    return false;
  }
  g_journal.active = true;
  return true;
}

void stop_log_journal() noexcept {
  if (!g_journal.active) {
    return;
  }
  log_unregister_sink(&keep_line, nullptr);
  const std::lock_guard<std::mutex> lock(g_journal.mutex);
  g_journal.next = 0U;
  g_journal.active = false;
}

bool log_journal_active() noexcept { return g_journal.active; }

std::uint64_t log_journal_mark() noexcept {
  const std::lock_guard<std::mutex> lock(g_journal.mutex);
  return g_journal.next;
}

LogJournalRead read_log_journal(std::uint64_t since, LogJournalLine *out,
                                std::size_t capacity) noexcept {
  const std::lock_guard<std::mutex> lock(g_journal.mutex);
  LogJournalRead read{};
  const std::uint64_t oldest = (g_journal.next > kLogJournalCapacity)
                                   ? g_journal.next - kLogJournalCapacity
                                   : 0U;
  std::uint64_t at = since;
  if (at < oldest) {
    read.dropped = oldest - at;
    at = oldest;
  }
  while ((at < g_journal.next) && (read.count < capacity) &&
         (out != nullptr)) {
    out[read.count++] = g_journal.lines[at % kLogJournalCapacity];
    ++at;
  }
  read.next = (at > g_journal.next) ? g_journal.next : at;
  return read;
}

void register_log_journal_commands() noexcept {
  // A run starts with no journal: shutting logging down dropped the sink
  // a previous run's journal used.
  stop_log_journal();
  static_cast<void>(console_register(kMarkSpec, &cmd_log_mark, nullptr));
  static_cast<void>(console_register(kSinceSpec, &cmd_log_since, nullptr));
}

} // namespace engine::core

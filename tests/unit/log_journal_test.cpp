// Checks the log journal (log_journal.h, issue #1329) through its console
// commands, as an agent calls them:
// - log_since before any log_mark fails and says to mark first;
// - log_since returns the lines logged after the mark, in order, with
//   their level and channel, leaves out the console's own lines, and
//   returns the mark to read from next;
// - a max shorter than what is waiting returns the oldest lines first and
//   a next mark that resumes exactly after them;
// - lines the ring no longer holds are reported as dropped, never missing
//   without a word.

#include "engine/core/console.h"
#include "engine/core/cvar.h"
#include "engine/core/log_journal.h"
#include "engine/core/logging.h"

#include <cstdio>
#include <cstring>

namespace {

using engine::core::ConsoleResult;
using engine::core::LogLevel;

int g_failures = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// What the console printed while one command ran, after its echo.
struct Printed final {
  char lines[16][320] = {};
  int count = 0;
  bool echoSeen = false;
};
Printed g_printed;

void capture(LogLevel, const char *channel, const char *message,
             void *) noexcept {
  if ((std::strcmp(channel, "console") != 0) || (g_printed.count >= 16)) {
    return;
  }
  if (!g_printed.echoSeen) {
    g_printed.echoSeen = true;
    return;
  }
  std::snprintf(g_printed.lines[g_printed.count++], 320, "%s", message);
}

ConsoleResult run(const char *line) noexcept {
  g_printed = Printed{};
  ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line, &result));
  return result;
}

void check_reads() noexcept {
  ConsoleResult result = run("log_since 0");
  expect(!result.ok && (std::strstr(result.error, "log_mark") != nullptr),
         "log_since before a mark says to mark first");

  result = run("log_mark");
  expect(result.ok && (result.type == engine::core::ConsoleValueType::Integer),
         "log_mark returns a mark");
  const long long mark = static_cast<long long>(result.integer);
  engine::core::log_message(LogLevel::Warning, "physics", "first");
  engine::core::console_print("console traffic");
  engine::core::log_message(LogLevel::Error, "assets", "second");

  char line[64] = {};
  std::snprintf(line, sizeof(line), "log_since %lld", mark);
  result = run(line);
  expect(result.ok && (g_printed.count == 2), "two lines since the mark");
  expect((std::strcmp(g_printed.lines[0], "[Warning][physics] first") == 0) &&
             (std::strcmp(g_printed.lines[1], "[Error][assets] second") == 0),
         "the lines come back in order, with level and channel");
  expect(result.integer == mark + 2, "the next mark follows the last line");

  std::snprintf(line, sizeof(line), "log_since %lld 1", mark);
  result = run(line);
  expect((g_printed.count == 1) && (result.integer == mark + 1),
         "max returns the oldest line and a mark right after it");
  std::snprintf(line, sizeof(line), "log_since %lld",
                static_cast<long long>(result.integer));
  result = run(line);
  expect((g_printed.count == 1) &&
             (std::strcmp(g_printed.lines[0], "[Error][assets] second") == 0),
         "reading from that mark resumes with the next line");
}

void check_drops() noexcept {
  const ConsoleResult marked = run("log_mark");
  const long long mark = static_cast<long long>(marked.integer);
  constexpr int kLogged = static_cast<int>(engine::core::kLogJournalCapacity) + 10;
  for (int i = 0; i < kLogged; ++i) {
    char text[32] = {};
    std::snprintf(text, sizeof(text), "line %d", i);
    engine::core::log_message(LogLevel::Info, "test", text);
  }
  char line[64] = {};
  std::snprintf(line, sizeof(line), "log_since %lld 2", mark);
  const ConsoleResult result = run(line);
  expect((g_printed.count == 3) &&
             (std::strcmp(g_printed.lines[0],
                          "(10 lines dropped before these)") == 0),
         "lines past the ring are reported as dropped");
  expect(std::strcmp(g_printed.lines[1], "[Info][test] line 10") == 0,
         "the oldest line still held comes first");
  expect(result.integer == mark + 12, "the next mark skips the dropped lines");
}

} // namespace

int main() {
  if (!engine::core::initialize_logging() ||
      !engine::core::initialize_cvars() ||
      !engine::core::initialize_console() ||
      !engine::core::log_register_sink(&capture, nullptr)) {
    std::fprintf(stderr, "FAIL: init\n");
    return 1;
  }
  engine::core::register_log_journal_commands();
  check_reads();
  check_drops();
  engine::core::stop_log_journal();
  engine::core::shutdown_console();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d log journal check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("log journal checks passed\n");
  return 0;
}

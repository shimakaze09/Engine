// Checks when a player's first scene is let go (startup_hold.h):
// - nothing is held until the hold begins, and no frame counts before it;
// - it goes on while anything loads or any pipeline is missing, whatever
//   the frames take, and ends with the first frame that has neither;
// - when its time is up it ends all the same, and the log warns of what is
//   missing, where a scene that got ready leaves a trace line alone;
// - it counts the frames it held, and an ended hold counts no more.

#include "startup_hold.h"

#include <cstring>
#include <string>
#include <vector>

#include "../test_harness.h"
#include "engine/core/logging.h"

namespace {

using engine::core::LogLevel;
using engine::runtime::StartupFrame;
using engine::runtime::StartupHold;

engine::tests::TestContext g_tests;

struct Line final {
  LogLevel level = LogLevel::Info;
  std::string text;
};

void keep_line(LogLevel level, const char *, const char *text,
               void *lines) noexcept {
  static_cast<std::vector<Line> *>(lines)->push_back({level, text});
}

/// The log's lines while one check runs.
class LogTape final {
public:
  LogTape() {
    g_tests.check(engine::core::log_register_sink(&keep_line, &m_lines),
                  "the log is listened to");
  }
  ~LogTape() { engine::core::log_unregister_sink(&keep_line, &m_lines); }
  LogTape(const LogTape &) = delete;
  LogTape &operator=(const LogTape &) = delete;

  const std::vector<Line> &lines() const noexcept { return m_lines; }

private:
  std::vector<Line> m_lines;
};

constexpr double kMaxSeconds = 10.0;
constexpr StartupFrame kReady{
    .loading = false, .drawsReady = true, .kindsWaiting = 0U, .seconds = 0.25};

void check_before() {
  const LogTape tape;
  StartupHold hold{};
  g_tests.check(!hold.holds() && !hold.end_frame(kReady) &&
                    !hold.end_frame(StartupFrame{}) && (hold.frames() == 0U),
                "a run that holds nothing back has no frame to end it");
  g_tests.check(tape.lines().empty(), "and logs nothing");
}

void check_ready() {
  const LogTape tape;
  StartupHold hold{};
  hold.begin(kMaxSeconds);
  g_tests.check(hold.holds(), "it holds from its beginning");
  StartupFrame loading = kReady;
  loading.loading = true;
  StartupFrame compiling = kReady;
  compiling.drawsReady = false;
  compiling.kindsWaiting = 3U;
  g_tests.check(!hold.end_frame(loading) && hold.holds(),
                "what still loads holds the scene");
  g_tests.check(!hold.end_frame(compiling) && hold.holds(),
                "and so does a missing pipeline");
  g_tests.check(hold.end_frame(kReady) && !hold.holds() &&
                    (hold.frames() == 3U),
                "the first frame with neither ends it, and counts");
  g_tests.check(!hold.end_frame(kReady) && (hold.frames() == 3U),
                "a hold that ended stays ended");
  g_tests.check(
      (tape.lines().size() == 1U) &&
          (tape.lines()[0].level == LogLevel::Trace) &&
          (tape.lines()[0].text.find("0.75 s, 3 frames") != std::string::npos),
      "one trace line says how long it took");
}

/// Frames of a second each that never get ready, up to the limit.
void check_timeout(const StartupFrame &unready, const char *expected) {
  const LogTape tape;
  StartupHold hold{};
  hold.begin(kMaxSeconds);
  int frames = 0;
  while (hold.holds() && (frames < 100)) {
    static_cast<void>(hold.end_frame(unready));
    ++frames;
  }
  g_tests.check((frames == static_cast<int>(kMaxSeconds)) &&
                    (hold.frames() == static_cast<unsigned int>(frames)),
                "a scene that never gets ready shows at the limit");
  g_tests.check((tape.lines().size() == 1U) &&
                    (tape.lines()[0].level == LogLevel::Warning) &&
                    (tape.lines()[0].text.find(expected) != std::string::npos),
                "and one warning says what is missing");
}

} // namespace

int main() {
  if (!engine::core::initialize_logging()) {
    g_tests.fail("the log starts");
    return g_tests.finish("startup_hold");
  }
  check_before();
  check_ready();
  check_timeout(
      {.loading = true, .drawsReady = true, .kindsWaiting = 0U, .seconds = 1.0},
      "part of it still loads, and 0 kinds");
  check_timeout({.loading = false,
                 .drawsReady = false,
                 .kindsWaiting = 7U,
                 .seconds = 1.0},
                "it has loaded, and 7 kinds");
  engine::core::shutdown_logging();
  return g_tests.finish("startup_hold");
}

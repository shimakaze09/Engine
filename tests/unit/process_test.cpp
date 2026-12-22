// Pins core's child-process runner (engine/core/process.h, #421) against a
// real child, engine_test_process_child: the exit status comes back; every
// argument reaches the child verbatim, shell metacharacters and quotes
// included; standard output and error are captured together, alone or
// discarded; a variable set after startup reaches the child; output past
// the capture is dropped without stalling the child, its first bytes kept
// or, asked for, its last; a timeout, a cancel flag and kill end a running
// child; a program that does not exist does not start; and poll reports a
// child's exit without waiting on it.

#include "../test_harness.h"

#include "engine/core/process.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#ifndef ENGINE_TEST_PROCESS_CHILD
#error "ENGINE_TEST_PROCESS_CHILD names the child program"
#endif

namespace {

using engine::core::ChildProcess;
using engine::core::ProcessCapture;
using engine::core::ProcessError;
using engine::core::ProcessSpec;
using engine::core::ProcessState;
using engine::core::ProcessStream;
using engine::tests::TestContext;

/// Runs the child with `args` after its path, capturing what `out` and
/// `err` say, to exit.
std::expected<int, ProcessError>
run_child(const std::vector<std::string> &args, ChildProcess &child,
          ProcessStream out = ProcessStream::Capture,
          ProcessStream err = ProcessStream::Capture,
          const engine::core::ProcessRunLimits &limits = {}) {
  std::vector<const char *> argv{ENGINE_TEST_PROCESS_CHILD};
  for (const std::string &arg : args) {
    argv.push_back(arg.c_str());
  }
  argv.push_back(nullptr);
  ProcessSpec spec{};
  spec.argv = argv.data();
  spec.standardOutput = out;
  spec.standardError = err;
  return engine::core::run_process(spec, child, limits);
}

void test_exit_status(TestContext &t) {
  for (const char *code : {"0", "3", "42"}) {
    ChildProcess child{};
    const auto result = run_child({"exit", code}, child);
    t.check(result.has_value() && (*result == std::atoi(code)),
            "the exit status comes back");
    t.check(child.state() == ProcessState::Exited, "the child reads Exited");
  }
}

void test_arguments_verbatim(TestContext &t) {
  const std::vector<std::string> args = {
      "echo-args", "plain", "two words", "", "quote\"inside",
      "trailing\\",  "back\\\\slash \"mix\"", "a&b|c;d$e>f<g", "%PATH%",
      "*?"};
  ChildProcess child{};
  const auto result = run_child(args, child);
  std::string expected{};
  for (std::size_t i = 1U; i < args.size(); ++i) {
    expected += "[" + args[i] + "]\n";
  }
  std::string got(child.output(), child.output_size());
  std::string normalized{};
  for (char c : got) {
    if (c != '\r') {
      normalized.push_back(c);
    }
  }
  t.check(result.has_value() && (*result == 0), "echo-args exits 0");
  t.check(normalized == expected, "every argument arrives verbatim");
  if (normalized != expected) {
    std::fprintf(stderr, "got:\n%s\nexpected:\n%s\n", normalized.c_str(),
                 expected.c_str());
  }
}

void test_streams(TestContext &t) {
  {
    ChildProcess child{};
    static_cast<void>(run_child({"write", "OUT", "ERR"}, child));
    t.check(std::strcmp(child.output(), "OUTERR") == 0,
            "both streams captured share the buffer in order");
  }
  {
    ChildProcess child{};
    static_cast<void>(run_child({"write", "OUT", "ERR"}, child,
                                ProcessStream::Discard,
                                ProcessStream::Capture));
    t.check(std::strcmp(child.output(), "ERR") == 0,
            "standard error alone is captured");
  }
  {
    ChildProcess child{};
    static_cast<void>(run_child({"write", "OUT", "ERR"}, child,
                                ProcessStream::Capture,
                                ProcessStream::Discard));
    t.check(std::strcmp(child.output(), "OUT") == 0,
            "standard output alone is captured");
  }
  {
    ChildProcess child{};
    const auto result = run_child({"write", "OUT", "ERR"}, child,
                                  ProcessStream::Discard,
                                  ProcessStream::Discard);
    t.check(result.has_value() && (child.output_size() == 0U),
            "discarded streams capture nothing");
  }
}

void test_environment(TestContext &t) {
#ifdef _WIN32
  _putenv_s("ENGINE_PROCESS_TEST_VALUE", "set-after-start");
#else
  setenv("ENGINE_PROCESS_TEST_VALUE", "set-after-start", 1);
#endif
  ChildProcess child{};
  static_cast<void>(run_child({"env", "ENGINE_PROCESS_TEST_VALUE"}, child));
  t.check(std::strcmp(child.output(), "set-after-start") == 0,
          "a variable set after startup reaches the child");
}

void test_truncation(TestContext &t) {
  ChildProcess child{};
  const auto result = run_child({"flood", "100000"}, child);
  t.check(result.has_value() && (*result == 0),
          "a child writing past the capture runs to exit");
  t.check(child.output_size() == engine::core::kProcessOutputBytes,
          "the capture keeps its full size");
  t.check(child.output_truncated(), "the capture says it was cut");
  t.check(child.output()[engine::core::kProcessOutputBytes] == '\0',
          "the capture stays null-terminated");
}

/// What the child's "count" mode writes: eight-byte numbered records.
std::string counted(std::size_t bytes) {
  std::string text{};
  for (std::size_t i = 0U; text.size() < bytes; ++i) {
    std::string number = std::to_string(i);
    text += std::string(7U - number.size(), '0') + number + " ";
  }
  text.resize(bytes);
  return text;
}

/// A capture of the end keeps a short output whole and a long one's last
/// bytes, in order, at least half a buffer of them.
void test_capture_end(TestContext &t) {
  constexpr std::size_t kLimit = engine::core::kProcessOutputBytes;
  for (const std::size_t bytes : {std::size_t{0U}, kLimit - 1U, kLimit,
                                  kLimit + 1U, 5U * kLimit + 123U}) {
    const std::string size = std::to_string(bytes);
    const char *const argv[] = {ENGINE_TEST_PROCESS_CHILD, "count",
                                size.c_str(), nullptr};
    ProcessSpec spec{};
    spec.argv = argv;
    spec.standardOutput = ProcessStream::Capture;
    spec.capture = ProcessCapture::End;
    ChildProcess child{};
    const auto result = engine::core::run_process(spec, child);
    const std::string written = counted(bytes);
    const std::string kept(child.output(), child.output_size());
    const bool cut = bytes > kLimit;
    const bool right =
        cut ? (written.ends_with(kept) && (kept.size() >= (kLimit / 2U)))
            : (kept == written);
    t.check(result.has_value() && (*result == 0) && right &&
                (child.output_truncated() == cut) &&
                (child.output()[child.output_size()] == '\0'),
            "a capture of the end keeps the last bytes written");
    if (!right) {
      std::fprintf(
          stderr, "wrote %zu bytes, kept %zu ending \"%s\"\n", bytes,
          kept.size(),
          kept.substr(kept.size() - std::min<std::size_t>(kept.size(), 24U))
              .c_str());
    }
  }
}

void test_ending_a_child(TestContext &t) {
  {
    ChildProcess child{};
    engine::core::ProcessRunLimits limits{};
    limits.timeoutMs = 50U;
    const auto result =
        run_child({"sleep", "60000"}, child, ProcessStream::Discard,
                  ProcessStream::Discard, limits);
    t.check(!result.has_value() && (result.error() == ProcessError::TimedOut),
            "a child past its timeout is killed and reported");
    t.check(child.exit_code() == ChildProcess::kKilledExitCode,
            "a killed child reads the killed status");
  }
  {
    std::atomic<bool> cancel{true};
    ChildProcess child{};
    engine::core::ProcessRunLimits limits{};
    limits.cancel = &cancel;
    const auto result =
        run_child({"sleep", "60000"}, child, ProcessStream::Discard,
                  ProcessStream::Discard, limits);
    t.check(!result.has_value() && (result.error() == ProcessError::Cancelled),
            "a cancelled run is killed and reported");
  }
}

void test_start_and_poll(TestContext &t) {
  const char *const missing[] = {"engine_no_such_program_1597", nullptr};
  ProcessSpec spec{};
  spec.argv = missing;
  ChildProcess child{};
  t.check(!child.start(spec) && (child.state() == ProcessState::Idle),
          "a program that does not exist does not start");
  const char *const empty[] = {nullptr};
  spec.argv = empty;
  t.check(!child.start(spec), "an empty argument vector does not start");

  const char *const sleeper[] = {ENGINE_TEST_PROCESS_CHILD, "sleep", "60000",
                                 nullptr};
  spec.argv = sleeper;
  t.check(child.start(spec), "a child starts");
  t.check(child.poll() == ProcessState::Running,
          "poll returns at once while the child runs");
  t.check(!child.start(spec), "a running child is not replaced");
  child.kill();
  t.check(child.state() == ProcessState::Exited, "kill ends it");

  const char *const quick[] = {ENGINE_TEST_PROCESS_CHILD, "exit", "7", nullptr};
  spec.argv = quick;
  t.check(child.start(spec), "a finished child's holder starts another");
  while (child.poll() == ProcessState::Running) {
    std::this_thread::yield();
  }
  t.check(child.exit_code() == 7, "poll reports the exit status");
}

} // namespace

int main() {
  TestContext t;
  test_exit_status(t);
  test_arguments_verbatim(t);
  test_streams(t);
  test_environment(t);
  test_truncation(t);
  test_capture_end(t);
  test_ending_a_child(t);
  test_start_and_poll(t);
  return t.finish("process_test");
}

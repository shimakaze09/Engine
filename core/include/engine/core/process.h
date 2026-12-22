// Declares the engine's one child-process runner: a program started
// with an explicit argument vector and no shell between, so every argument
// reaches it verbatim; its standard output and error inherited, discarded
// or captured; either run to exit with a timeout and a cancel flag, or
// started and polled so a frame never waits on it. The platform layer
// implements it over Win32 on Windows and over SDL's process API
// elsewhere (core/src/platform_process_backend.h).

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace engine::core {

/// Where one of a child's output streams goes.
enum class ProcessStream : std::uint8_t {
  Inherit, ///< This process's own stream.
  Discard, ///< The null device.
  Capture, ///< The child's output buffer (ChildProcess::output).
};

/// Which part of an output longer than the capture is kept.
enum class ProcessCapture : std::uint8_t {
  Beginning, ///< The first kProcessOutputBytes.
  End,       ///< The last bytes, at least half of kProcessOutputBytes.
};

/// What to run and where its output goes. With both streams captured they
/// share the buffer in the order the child wrote them.
struct ProcessSpec final {
  /// The argument vector, null-terminated: argv[0] names the program, as
  /// a path or as a name found on PATH.
  const char *const *argv = nullptr;
  ProcessStream standardOutput = ProcessStream::Inherit;
  ProcessStream standardError = ProcessStream::Inherit;
  /// End for a tool that says why it failed last, after output that may
  /// be longer than the capture.
  ProcessCapture capture = ProcessCapture::Beginning;
};

/// The most captured output a child keeps, ProcessSpec::capture saying
/// which part of a longer one. The rest is still read, so the child never
/// stalls on a full pipe, and dropped, and output_truncated says so.
inline constexpr std::size_t kProcessOutputBytes = 16384U;

/// Where a ChildProcess is in its life.
enum class ProcessState : std::uint8_t {
  Idle,    ///< Nothing started, or start failed.
  Running, ///< Started and not yet seen to exit.
  Exited,  ///< Exited, or killed; exit_code holds its status.
};

/// One child process, owned: started, polled to exit, its captured output
/// kept. Destroying one that still runs kills it and waits for it, so no
/// child outlives its owner. Not copyable; one thread at a time.
class ChildProcess final {
public:
  ChildProcess() noexcept = default;
  ~ChildProcess() noexcept;
  ChildProcess(const ChildProcess &) = delete;
  ChildProcess &operator=(const ChildProcess &) = delete;

  /// Starts `spec`'s program. False, staying Idle with nothing started,
  /// when the argument vector is empty, this one already holds a running
  /// child, or the program cannot start (not found, not executable, or a
  /// platform with no processes, the web). A finished child's output is
  /// cleared first. Standard input is the null device.
  bool start(const ProcessSpec &spec) noexcept;

  /// Reads what the child has written since the last call, without
  /// waiting, and whether it has exited. Exited sets exit_code and
  /// releases the child. Call it each frame while it returns Running.
  ProcessState poll() noexcept;

  /// Ends a running child at once and waits for it; it then reads as
  /// Exited with exit_code kKilledExitCode. Nothing when none runs.
  void kill() noexcept;

  ProcessState state() const noexcept { return state_; }
  /// The status the child exited with: 0 for success; a crash or a
  /// signal reads negative on POSIX and as the OS's failure code on
  /// Windows. -1 before it exits.
  int exit_code() const noexcept { return exitCode_; }
  /// The captured output, null-terminated; empty when nothing was captured.
  const char *output() const noexcept { return output_; }
  std::size_t output_size() const noexcept { return outputSize_; }
  /// Whether the child wrote more than kProcessOutputBytes.
  bool output_truncated() const noexcept { return truncated_; }

  /// exit_code of a child kill() ended.
  static constexpr int kKilledExitCode = -9;

private:
  void drain() noexcept;
  void release() noexcept;

  void *handle_ = nullptr;
  ProcessState state_ = ProcessState::Idle;
  int exitCode_ = -1;
  std::size_t outputSize_ = 0U;
  bool truncated_ = false;
  ProcessCapture capture_ = ProcessCapture::Beginning;
  char output_[kProcessOutputBytes + 1U] = {};
};

/// Why run_process has no exit status to return.
enum class ProcessError : std::uint8_t {
  NotStarted, ///< ChildProcess::start failed.
  TimedOut,   ///< It ran past the timeout and was killed.
  Cancelled,  ///< The cancel flag was set and it was killed.
};

/// Bounds on a run_process call.
struct ProcessRunLimits final {
  /// Milliseconds the child may run before it is killed; 0 for no limit.
  std::uint32_t timeoutMs = 0U;
  /// Checked while the child runs; once true, the child is killed.
  const std::atomic<bool> *cancel = nullptr;
};

/// Runs `spec` to exit on the calling thread, polling `child`, and returns
/// its exit status, or why there is none. `child` keeps the captured
/// output afterwards. Waits in steps of a millisecond.
std::expected<int, ProcessError>
run_process(const ProcessSpec &spec, ChildProcess &child,
            const ProcessRunLimits &limits = {}) noexcept;

} // namespace engine::core

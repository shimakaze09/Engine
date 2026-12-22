// Implements the child-process runner declared in process.h over the
// platform backend (platform_process_backend.h): the capture buffer that
// keeps the first or the last bytes and drains the rest, the poll and kill
// life cycle, and run_process's timeout and cancel flag.

#include "engine/core/process.h"

#include "platform_process_backend.h"

#include <chrono>
#include <cstring>
#include <thread>

namespace engine::core {

ChildProcess::~ChildProcess() noexcept { kill(); }

bool ChildProcess::start(const ProcessSpec &spec) noexcept {
  if ((state_ == ProcessState::Running) || (spec.argv == nullptr) ||
      (spec.argv[0] == nullptr)) {
    return false;
  }
  state_ = ProcessState::Idle;
  exitCode_ = -1;
  outputSize_ = 0U;
  truncated_ = false;
  capture_ = spec.capture;
  output_[0] = '\0';
  handle_ = process_backend::spawn(spec);
  if (handle_ == nullptr) {
    return false;
  }
  state_ = ProcessState::Running;
  return true;
}

void ChildProcess::drain() noexcept {
  char scratch[1024] = {};
  for (;;) {
    const std::size_t room = kProcessOutputBytes - outputSize_;
    char *target = (room > 0U) ? (output_ + outputSize_) : scratch;
    const std::size_t want = (room > 0U) ? room : sizeof(scratch);
    const std::size_t read = process_backend::read(handle_, target, want);
    if (read == 0U) {
      break;
    }
    if (room > 0U) {
      outputSize_ += read;
      continue;
    }
    truncated_ = true;
    if (capture_ == ProcessCapture::End) {
      // Only what does not fit costs the older half, so output that ends
      // on the buffer's last byte is kept whole.
      constexpr std::size_t kHalf = kProcessOutputBytes / 2U;
      static_assert((kProcessOutputBytes % 2U == 0U) &&
                    (sizeof(scratch) <= kHalf));
      std::memcpy(output_, output_ + kHalf, kHalf);
      std::memcpy(output_ + kHalf, scratch, read);
      outputSize_ = kHalf + read;
    }
  }
  output_[outputSize_] = '\0';
}

void ChildProcess::release() noexcept {
  process_backend::release(handle_);
  handle_ = nullptr;
  state_ = ProcessState::Exited;
}

ProcessState ChildProcess::poll() noexcept {
  if (state_ != ProcessState::Running) {
    return state_;
  }
  drain();
  int status = -1;
  if (!process_backend::reap(handle_, false, &status)) {
    return state_;
  }
  drain();
  exitCode_ = status;
  release();
  return state_;
}

void ChildProcess::kill() noexcept {
  if (state_ != ProcessState::Running) {
    return;
  }
  process_backend::terminate(handle_);
  int status = -1;
  static_cast<void>(process_backend::reap(handle_, true, &status));
  drain();
  exitCode_ = kKilledExitCode;
  release();
}

std::expected<int, ProcessError>
run_process(const ProcessSpec &spec, ChildProcess &child,
            const ProcessRunLimits &limits) noexcept {
  if (!child.start(spec)) {
    return std::unexpected(ProcessError::NotStarted);
  }
  const auto started = std::chrono::steady_clock::now();
  while (child.poll() == ProcessState::Running) {
    if ((limits.cancel != nullptr) &&
        limits.cancel->load(std::memory_order_acquire)) {
      child.kill();
      return std::unexpected(ProcessError::Cancelled);
    }
    const auto elapsed = std::chrono::steady_clock::now() - started;
    if ((limits.timeoutMs > 0U) &&
        (elapsed >= std::chrono::milliseconds(limits.timeoutMs))) {
      child.kill();
      return std::unexpected(ProcessError::TimedOut);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return child.exit_code();
}

} // namespace engine::core

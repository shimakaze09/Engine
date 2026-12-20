// Declares the editor's Reimport: a queue of source assets to cook again,
// each cooked by the asset packer the editor ships beside itself, run as a
// child process one at a time and polled each frame, so the editor keeps
// drawing while it cooks and a crash in an importer ends only the child.
// A cook writes its outputs and then its stamp; the mesh hot-reload poll
// sees the stamp change and swaps the new mesh in, or keeps the old one
// serving when the cook failed. asset_reimport and asset_reimport_status
// give an agent the same queue (decision 0027).

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>

#include "engine/core/process.h"

namespace engine::editor {

/// Jobs the queue holds, queued, running and finished; a new request
/// takes the oldest finished job's place.
inline constexpr std::size_t kReimportJobCapacity = 16U;
/// Longest source or output path a job holds, terminator included.
inline constexpr std::size_t kReimportPathBytes = 512U;
/// How much of a cook's output a finished job keeps: its last bytes,
/// where the packer says why it failed.
inline constexpr std::size_t kReimportMessageBytes = 1024U;
/// How long one cook may run before it is ended and reported as failed.
inline constexpr std::uint64_t kReimportTimeoutNs = 600ULL * 1000000000ULL;
/// How long the editor's shutdown waits for a running cook to finish.
inline constexpr std::uint64_t kReimportShutdownWaitNs = 30ULL * 1000000000ULL;

/// Where a job is.
enum class ReimportState : std::uint8_t {
  Queued,
  Running,
  Succeeded,
  Failed,
};

/// Why a request was refused; nothing is queued.
enum class ReimportRefusal : std::uint8_t {
  /// The path is empty, does not fit, or names no file.
  NoSuchSource,
  /// Not the source form of a type the packer cooks one file at a time.
  NotCookable,
  /// Every job is queued or running.
  QueueFull,
  /// No asset packer where ENGINE_ASSET_PACKER names one, nor beside the
  /// editor.
  NoPacker,
};

/// One source cooked again, and how that went.
struct ReimportJob final {
  /// 0 for a slot that never held a job; ids start at 1 and only grow.
  std::uint32_t id = 0U;
  ReimportState state = ReimportState::Queued;
  /// The source, as the request named it.
  char source[kReimportPathBytes] = {};
  /// Where the cook writes the primary output: the one the catalog
  /// already records for the source, else the source's name with its
  /// type's cooked suffix. Set when the job starts.
  char output[kReimportPathBytes] = {};
  /// The packer's exit status once finished; -1 when it never ran.
  int exitCode = -1;
  /// When finished: the tail of the packer's output, or why it did not
  /// run or was ended.
  char message[kReimportMessageBytes] = {};
};

/// The editor's reimport queue. Main thread only. Destroying it ends a
/// cook still running.
class ReimportQueue final {
public:
  /// Queues a cook of the source at OS path `sourcePath` and returns its
  /// job id. A cook of that source already waiting is the one returned,
  /// since it will read the settings as they are when it starts; one
  /// already running is followed by a new one.
  std::expected<std::uint32_t, ReimportRefusal>
  request(const char *sourcePath) noexcept;

  /// Advances the queue: reaps a finished cook, then starts the next one
  /// waiting. `nowNs` is a monotonic clock (core::platform_ticks_ns) that
  /// bounds a cook's run. Returns whether a cook finished, so the caller
  /// reads again what it wrote. Call once a frame.
  bool update(std::uint64_t nowNs) noexcept;

  /// Waits for a running cook to finish, up to `timeoutNs` before it is
  /// ended, and drops the jobs still waiting; the next session starts
  /// empty. For shutdown, where a cook ended part way would leave its
  /// outputs and stamp out of step.
  void finish(std::uint64_t timeoutNs) noexcept;

  /// The job with `id`, or nullptr when the queue no longer holds it.
  const ReimportJob *find(std::uint32_t id) const noexcept;
  /// The newest job for `sourcePath`, or nullptr when there is none.
  const ReimportJob *latest_for(const char *sourcePath) const noexcept;

private:
  ReimportJob *free_slot() noexcept;
  void start_next(std::uint64_t nowNs) noexcept;
  void finish_running(bool ended) noexcept;

  ReimportJob jobs_[kReimportJobCapacity] = {};
  std::uint32_t nextId_ = 1U;
  /// Index of the running job in jobs_, or kReimportJobCapacity.
  std::size_t running_ = kReimportJobCapacity;
  std::uint64_t runningSinceNs_ = 0U;
  core::ChildProcess child_{};
};

/// Text naming `refusal`, for a log line or a console failure.
const char *reimport_refusal_text(ReimportRefusal refusal) noexcept;
/// "queued", "running", "succeeded" or "failed".
const char *reimport_state_name(ReimportState state) noexcept;

/// Copies the last bytes of a child's captured output `text` that fit
/// `out`, from a line start when it is cut, without the trailing newline:
/// where the asset packer says why it failed.
void keep_output_tail(const char *text, std::size_t length, char *out,
                      std::size_t size) noexcept;

/// Writes the asset packer's path to `out`: the file the
/// ENGINE_ASSET_PACKER environment variable names when it is set, else
/// the packer shipped beside the editor (core::find_app_content_file).
/// False, `out` empty, when there is none.
bool locate_asset_packer(char *out, std::size_t size) noexcept;

/// Registers asset_reimport, which queues a cook of a source and returns
/// its job id, and asset_reimport_status, which returns a job's state and
/// prints its source, output, exit status and message, on `queue`, which
/// must outlive them. False when the console refuses either.
bool register_reimport_commands(ReimportQueue *queue) noexcept;

} // namespace engine::editor

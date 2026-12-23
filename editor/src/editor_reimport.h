// Declares the editor's Reimport: a queue of source assets to cook again,
// each cooked by the asset packer the editor ships beside itself
// (editor_asset_packer.h), run as a child process one at a time and polled
// each frame, so the editor keeps drawing while it cooks and a crash in an
// importer ends only the child. A cook writes its outputs and then its
// stamp; the mesh hot-reload poll sees the stamp change and swaps the new
// mesh in, and the shader poll sees a surface's new binaries and links
// them. A cook that failed keeps what is loaded serving. asset_reimport
// and asset_reimport_status give an agent the same queue (decision 0027).

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>

#include "engine/core/process.h"

namespace engine::runtime {
struct AssetMove;
} // namespace engine::runtime

namespace engine::editor {

/// Jobs the queue holds, queued, running and finished; a new request
/// takes the oldest finished job's place.
inline constexpr std::size_t kReimportJobCapacity = 16U;
/// Longest source or output path a job holds, terminator included.
inline constexpr std::size_t kReimportPathBytes = 512U;
/// How much of a cook's output a finished job keeps: its last bytes,
/// among which the packer says why it failed.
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
  /// The source is a surface, and there is no shader compiler beside the
  /// packer to cook it with.
  NoShaderCompiler,
};

/// One source cooked again, and how that went.
struct ReimportJob final {
  /// 0 for a slot that never held a job; ids start at 1 and only grow.
  std::uint32_t id = 0U;
  ReimportState state = ReimportState::Queued;
  /// The source, as the request named it, or where a move put it while
  /// the job waited.
  char source[kReimportPathBytes] = {};
  /// The source's path in the project, the same however an OS path to it
  /// is spelled, so it is what tells two requests for one source apart
  /// from two for different ones. The path as named for a source outside
  /// the project's assets.
  char asset[kReimportPathBytes] = {};
  /// Where the cook writes the primary output: the one the catalog
  /// already records for the source, else the source's name with its
  /// type's cooked suffix, or a surface's cooked index. Set when the job
  /// starts.
  char output[kReimportPathBytes] = {};
  /// The packer's exit status once finished; -1 when it never ran.
  int exitCode = -1;
  /// When finished: the end of what the packer printed, led by why it
  /// failed when it did (packer_failure_text), or why it did not run or
  /// was ended.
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
  /// bounds a cook's run. Returns whether a cook finished since the last
  /// call, so the caller reads again what it wrote. Call once a frame.
  bool update(std::uint64_t nowNs) noexcept;

  /// Waits for a running cook to finish, up to `timeoutNs` before it is
  /// ended, and starts none after it; the next update does. For a move,
  /// whose files a cook must not be reading or writing meanwhile.
  void settle(std::uint64_t timeoutNs) noexcept;

  /// Points every waiting job whose source `move` carried at where the
  /// source is now, so it cooks there. A finished job keeps the paths it
  /// cooked. Call it once the files have moved and before the catalog
  /// follows them (runtime::editor_relocate_moved_assets).
  void follow_move(const runtime::AssetMove &move) noexcept;

  /// Settles, then drops every job; the next session starts empty. For
  /// shutdown, where a cook ended part way would leave its outputs and
  /// stamp out of step.
  void finish(std::uint64_t timeoutNs) noexcept;

  /// The job with `id`, or nullptr when the queue no longer holds it.
  const ReimportJob *find(std::uint32_t id) const noexcept;
  /// The newest job for the source at OS path `sourcePath`, however it is
  /// spelled, or nullptr when there is none.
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
  /// Whether a cook finished that no update has reported yet.
  bool unreported_ = false;
  core::ChildProcess child_{};
};

/// Whether `sourcePath` is a source the queue cooks: a model or a surface,
/// by its suffix.
bool is_reimportable(const char *sourcePath) noexcept;

/// Text naming `refusal`, for a log line or a console failure.
const char *reimport_refusal_text(ReimportRefusal refusal) noexcept;
/// "queued", "running", "succeeded" or "failed".
const char *reimport_state_name(ReimportState state) noexcept;

/// Registers asset_reimport, which queues a cook of a source and returns
/// its job id, and asset_reimport_status, which returns a job's state and
/// prints its source, output, exit status and message, on `queue`, which
/// must outlive them. False when the console refuses either.
bool register_reimport_commands(ReimportQueue *queue) noexcept;

} // namespace engine::editor

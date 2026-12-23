// Declares asset streaming types and APIs for the Engine content system.

#pragma once

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "engine/core/cvar.h"
#include "engine/core/native_thread.h"

#include "engine/content/asset_metadata.h"
#include "engine/core/status.h"

namespace engine::content {

/// Priority levels for async load requests (highest = Immediate).
enum class LoadPriority : std::uint8_t {
  Low = 0,
  Normal = 1,
  High = 2,
  Immediate = 3
};

/// Loading states tracked per request.
enum class LoadingState : std::uint8_t {
  Queued = 0,
  Loading = 1,
  Uploading = 2,
  Ready = 3,
  Failed = 4
};

/// Opaque handle returned by load_async.  Users poll with is_ready() or
/// block with wait().
struct LoadHandle final {
  std::uint32_t index = 0xFFFFFFFFU;
  std::uint32_t generation = 0U;

  static constexpr std::uint32_t kInvalid = 0xFFFFFFFFU;

  /// True for handles returned by a successful load_asset_async.
  [[nodiscard]] bool valid() const noexcept { return index != kInvalid; }

  friend constexpr bool operator==(const LoadHandle &,
                                   const LoadHandle &) = default;
};

inline constexpr LoadHandle kInvalidLoadHandle{};

/// Performs CPU-side asset loading for a streaming request.
using AssetLoadCallback = bool (*)(AssetId id, const char *path,
                                   std::uint64_t *outSizeBytes,
                                   void *userData) noexcept;

/// Performs main-thread upload for a loaded streaming request.
using AssetUploadCallback = bool (*)(AssetId id, void *userData) noexcept;

/// Per-request payload tracked inside the streaming queue.
struct LoadRequest final {
  AssetId assetId = kInvalidAssetId;
  std::array<char, 260U> sourcePath{};
  LoadPriority priority = LoadPriority::Normal;
  LoadingState state = LoadingState::Queued;
  std::uint64_t loadedSizeBytes = 0ULL;
  /// When the cook at `sourcePath` last changed
  /// (cooked_generation_write_time), read right before its load ran, so a
  /// cook that lands during the load or after it shows as another time. 0
  /// before the load, and when no file was there.
  std::int64_t cookWriteTime = 0;
  /// When the request was queued, in queue order: among equal priorities
  /// the older request is scheduled first, whatever slot it occupies.
  std::uint64_t enqueueOrdinal = 0ULL;
  std::uint32_t generation = 1U;
  bool loadInProgress = false;
  /// Pinned while the upload pump is inside this request's callback outside
  /// the queue lock, the upload-side analogue of loadInProgress: cancellation
  /// must not reset the slot mid-callback, or a "successful" cancel coexists
  /// with completed upload side effects nothing tracks.
  bool uploadInProgress = false;
  bool occupied = false;
};

/// Fixed-capacity streaming queue processed by a background IO worker pool.
struct AssetStreamingQueue final {
  AssetStreamingQueue() noexcept = default;
  ~AssetStreamingQueue() noexcept;

  AssetStreamingQueue(const AssetStreamingQueue &) = delete;
  AssetStreamingQueue &operator=(const AssetStreamingQueue &) = delete;

  static constexpr std::size_t kMaxRequests = 1024U;
  static constexpr std::size_t kWorkerCount = 4U;
  LoadRequest requests[kMaxRequests]{};
  std::size_t count = 0U;

  // Budget cvars are read each frame through handles (no name scan on
  // the frame path) into the two effective values below:
  core::CVarRef streamingBudgetMbCvar{"asset.streaming_budget_mb"};
  core::CVarRef maxUploadsPerFrameCvar{"asset.max_uploads_per_frame"};
  std::uint64_t streamingBudgetBytes = 256ULL * 1024ULL * 1024ULL; // 256 MB
  std::uint32_t maxUploadsPerFrame = 8U;

  // Frame-local tracking:
  std::uint64_t inflight_bytes_this_frame = 0ULL;
  // The ordinal the next queued request takes (see LoadRequest).
  std::uint64_t nextEnqueueOrdinal = 0ULL;
  std::uint32_t uploads_this_frame = 0U;

  AssetLoadCallback loadCallback = nullptr;
  AssetUploadCallback uploadCallback = nullptr;
  void *callbackUserData = nullptr;

  mutable std::mutex mutex{};
  mutable std::condition_variable stateChanged{};
  std::array<core::NativeThread, kWorkerCount> workerThreads{};
  bool workerRunning = false;
  bool workerStopRequested = false;
};

// ---- Lifecycle ----

/// Initialise the streaming queue. Registers CVars.
bool initialize_asset_streaming(AssetStreamingQueue *queue) noexcept;
/// The same, spawning through a caller-supplied table so a test can refuse
/// a worker and drive the rollback: every already-started worker is asked
/// to stop and joined, workerRunning clears, and the queue reports failure
/// with no thread left behind.
bool initialize_asset_streaming(AssetStreamingQueue *queue,
                                const core::ThreadOps &threadOps) noexcept;

/// Shutdown and drain all pending requests.
void shutdown_asset_streaming(AssetStreamingQueue *queue) noexcept;

// ---- Request management ----

/// Queue an async load.  Returns a LoadHandle for polling.  Re-requesting an
/// asset joins its live request; a Failed slot for the same asset is
/// reclaimed (generation-bumped, stale handles rejected) instead of leaking.
/// An invalid handle comes with its reason in *outStatus when asked for:
/// InvalidArgument (null queue or invalid id; detail 1 when the source
/// path does not fit a request) or CapacityExhausted (queue full).
LoadHandle load_asset_async(AssetStreamingQueue *queue, AssetId id,
                            const char *sourcePath, LoadPriority priority,
                            core::Status *outStatus = nullptr) noexcept;

/// Update the priority of a queued (not yet loading) request.
bool update_load_priority(AssetStreamingQueue *queue, LoadHandle handle,
                          LoadPriority newPriority) noexcept;

/// Cancel a pending request. Fails (returns false) once the request's
/// callback work is in flight — a worker inside the load callback or the
/// pump inside the upload callback — because the slot cannot be reclaimed
/// mid-callback without the callback's side effects escaping tracking; the
/// caller instead observes the terminal state and releases it.
bool cancel_load(AssetStreamingQueue *queue, LoadHandle handle) noexcept;

/// Release a completed or failed request slot after the caller has observed its
/// terminal state.
bool release_load(AssetStreamingQueue *queue, LoadHandle handle) noexcept;

// ---- Polling ----

/// Check if the load has reached the Ready state.
bool is_load_ready(const AssetStreamingQueue *queue,
                   LoadHandle handle) noexcept;

/// Get current loading state.
LoadingState get_load_state(const AssetStreamingQueue *queue,
                            LoadHandle handle) noexcept;

/// Default bound for wait_for_load before it gives up with a diagnostic.
inline constexpr std::uint32_t kWaitForLoadDefaultTimeoutMs = 5000U;

/// Blocking wait until the request reaches Ready or Failed, bounded by
/// timeoutMs. Progress requires the main thread to pump
/// update_asset_streaming; a caller that owns that pump (or a headless frame
/// that skips it) would otherwise deadlock, so the wait times out with an
/// error diagnostic. Returns the request state observed on exit (Failed for
/// stale or invalid handles); shutdown wakes all waiters.
LoadingState wait_for_load(const AssetStreamingQueue *queue, LoadHandle handle,
                           std::uint32_t timeoutMs =
                               kWaitForLoadDefaultTimeoutMs) noexcept;

// ---- Per-frame processing ----

/// Called once per frame on the main thread. Performs GPU uploads from
/// Uploading to Ready up to maxUploadsPerFrame, then schedules the
/// highest-priority queued requests while the worker pool and frame budget
/// allow more work.
///
/// @param loadCallback   Called for each request that needs file IO.  Should
///                       read the asset file into CPU memory and return true
///                       on success.  May run concurrently on streaming worker
///                       threads.  May be nullptr for budget-only tests.
/// @param uploadCallback Called for each request that needs GPU upload.  Should
///                       upload to the device and return true on success.
///                       May be
///                       nullptr for budget-only tests.
/// @param userData       Forwarded to both callbacks. Must be safe for
///                       concurrent load callbacks when loadCallback is used.
/// @return Number of requests that transitioned to Ready this frame.
std::size_t update_asset_streaming(
    AssetStreamingQueue *queue,
    AssetLoadCallback loadCallback,
    AssetUploadCallback uploadCallback,
    void *userData) noexcept;

/// Reset per-frame counters. Call at the start of each frame.
void begin_streaming_frame(AssetStreamingQueue *queue) noexcept;

/// Query how many requests are currently queued or in-flight.
std::size_t pending_load_count(const AssetStreamingQueue *queue) noexcept;

/// One request that reached Ready or Failed, as get_terminal_load and
/// collect_terminal_loads report it.
struct TerminalLoad final {
  LoadHandle handle{};
  AssetId assetId = kInvalidAssetId;
  LoadingState state = LoadingState::Queued;
  /// The cook the request loaded or failed to load: its
  /// LoadRequest::cookWriteTime.
  std::int64_t cookWriteTime = 0;
};

/// Reports the Ready or Failed request `handle` names. False, writing
/// nothing, while that request still runs and once the handle is stale.
bool get_terminal_load(const AssetStreamingQueue *queue, LoadHandle handle,
                       TerminalLoad *out) noexcept;

/// Copies every Ready or Failed request into `out`, up to `capacity`, and
/// returns how many were written. A snapshot taken under the queue's lock,
/// so a caller retiring terminal requests needs neither the lock nor the
/// queue's slots; each handle is released with release_load as usual.
std::size_t collect_terminal_loads(const AssetStreamingQueue *queue,
                                   TerminalLoad *out,
                                   std::size_t capacity) noexcept;

} // namespace engine::content

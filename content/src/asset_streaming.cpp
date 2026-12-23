// Implements asset streaming behavior for the Engine content system.

#include "engine/content/asset_streaming.h"

#include "engine/content/asset_staleness.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/thread_affinity.h"

namespace engine::content {

namespace {

constexpr std::uint64_t kUnknownLoadBudgetBytes = 64ULL * 1024ULL * 1024ULL;

#if defined(ENGINE_WEB_PTHREAD_POOL_SIZE)
// A build whose threads all come from a fixed prewarmed pool (the web
// page's) shares it with the job system's workers (root CMakeLists).
static_assert(AssetStreamingQueue::kWorkerCount + ENGINE_WEB_JOB_WORKERS <=
                  ENGINE_WEB_PTHREAD_POOL_SIZE,
              "the web thread budget cannot hold the streaming workers");
#endif

/// Writes path data.
void write_path(std::array<char, 260U> *out, const char *src) noexcept {
  out->fill('\0');
  if (src == nullptr) {
    return;
  }
  const std::size_t len = std::strlen(src);
  const std::size_t maxCopy = out->size() - 1U;
  const std::size_t copyLen = (len > maxCopy) ? maxCopy : len;
  if (copyLen > 0U) {
    std::memcpy(out->data(), src, copyLen);
  }
  (*out)[copyLen] = '\0';
}

/// Finds the matching object or resource for free request.
std::uint32_t find_free_request(const AssetStreamingQueue *queue) noexcept {
  for (std::uint32_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
    if (!queue->requests[i].occupied) {
      return i;
    }
  }
  return LoadHandle::kInvalid;
}

/// Returns the next non-zero generation for a reused request slot.
std::uint32_t next_generation(std::uint32_t generation) noexcept {
  ++generation;
  return generation == 0U ? 1U : generation;
}

/// Clears one request slot while invalidating handles that reference it.
void reset_request_unlocked(AssetStreamingQueue *queue,
                            std::uint32_t index) noexcept {
  const std::uint32_t generation =
      next_generation(queue->requests[index].generation);
  queue->requests[index] = LoadRequest{};
  queue->requests[index].generation = generation;
}

/// Checks whether a handle still references the current request generation.
bool is_current_handle_unlocked(const AssetStreamingQueue *queue,
                                LoadHandle handle) noexcept {
  return handle.valid() && (handle.index < AssetStreamingQueue::kMaxRequests) &&
         (queue->requests[handle.index].generation == handle.generation);
}

/// The Queued request to schedule next: highest priority, then the oldest
/// among equals. Slot index says nothing about age -- a new request takes
/// the lowest free slot -- so choosing by it let newer requests overtake an
/// older one indefinitely.
std::uint32_t
pick_highest_priority_queued(const AssetStreamingQueue *queue) noexcept {
  std::uint32_t best = LoadHandle::kInvalid;
  for (std::uint32_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
    const LoadRequest &req = queue->requests[i];
    if (!req.occupied || (req.state != LoadingState::Queued)) {
      continue;
    }
    if (best == LoadHandle::kInvalid) {
      best = i;
      continue;
    }
    const LoadRequest &current = queue->requests[best];
    const auto priority = static_cast<std::uint8_t>(req.priority);
    const auto bestPriority = static_cast<std::uint8_t>(current.priority);
    if ((priority > bestPriority) ||
        ((priority == bestPriority) &&
         (req.enqueueOrdinal < current.enqueueOrdinal))) {
      best = i;
    }
  }
  return best;
}

/// Counts load jobs already assigned to the worker pool.
std::size_t active_load_count_unlocked(
    const AssetStreamingQueue *queue) noexcept {
  std::size_t count = 0U;
  for (std::uint32_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
    const LoadRequest &req = queue->requests[i];
    if (req.occupied &&
        ((req.state == LoadingState::Loading) || req.loadInProgress)) {
      ++count;
    }
  }
  return count;
}

/// Counts loaded bytes waiting for main-thread upload.
std::uint64_t pending_upload_bytes_unlocked(
    const AssetStreamingQueue *queue) noexcept {
  std::uint64_t bytes = 0ULL;
  for (std::uint32_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
    const LoadRequest &req = queue->requests[i];
    if (req.occupied && (req.state == LoadingState::Uploading)) {
      bytes += req.loadedSizeBytes;
    }
  }
  return bytes;
}

/// Computes how many worker loads can be admitted before their sizes are known.
std::size_t budgeted_load_slots(std::uint64_t streamingBudgetBytes,
                                std::uint64_t pendingUploadBytes) noexcept {
  if (pendingUploadBytes >= streamingBudgetBytes) {
    return 0U;
  }

  const std::uint64_t availableBytes = streamingBudgetBytes - pendingUploadBytes;
  std::size_t slots =
      static_cast<std::size_t>(availableBytes / kUnknownLoadBudgetBytes);
  if (slots == 0U) {
    slots = 1U;
  }
  if (slots > AssetStreamingQueue::kWorkerCount) {
    slots = AssetStreamingQueue::kWorkerCount;
  }
  return slots;
}

/// Resets queue request state while the queue mutex is already held.
void reset_requests_unlocked(AssetStreamingQueue *queue) noexcept {
  for (std::size_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
    reset_request_unlocked(queue, static_cast<std::uint32_t>(i));
  }
  queue->count = 0U;
  queue->inflight_bytes_this_frame = 0ULL;
  queue->uploads_this_frame = 0U;
  queue->loadCallback = nullptr;
  queue->uploadCallback = nullptr;
  queue->callbackUserData = nullptr;
}

/// Finds a queued worker job while the queue mutex is already held.
std::uint32_t find_worker_job_unlocked(const AssetStreamingQueue *queue)
    noexcept {
  for (std::uint32_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
    const LoadRequest &req = queue->requests[i];
    if (req.occupied && (req.state == LoadingState::Loading) &&
        !req.loadInProgress) {
      return i;
    }
  }
  return LoadHandle::kInvalid;
}

/// What a worker's load left: whether it worked, how large the asset is,
/// and which cook it ran on.
struct WorkerResult final {
  bool loaded = false;
  std::uint64_t sizeBytes = 0ULL;
  std::int64_t cookWriteTime = 0;
};

/// Moves the request a worker loaded for on to its next state while the
/// queue mutex is already held; one that no longer is that load stays as
/// it is.
void finish_worker_job_unlocked(AssetStreamingQueue *queue, std::uint32_t index,
                                AssetId assetId,
                                const WorkerResult &result) noexcept {
  if (index >= AssetStreamingQueue::kMaxRequests) {
    return;
  }
  LoadRequest &request = queue->requests[index];
  if (!request.occupied || !request.loadInProgress ||
      (request.assetId != assetId) ||
      (request.state != LoadingState::Loading)) {
    return;
  }
  request.loadInProgress = false;
  request.loadedSizeBytes = result.sizeBytes;
  request.cookWriteTime = result.cookWriteTime;
  request.state =
      result.loaded ? LoadingState::Uploading : LoadingState::Failed;
  if (!result.loaded) {
    core::log_message(core::LogLevel::Error, "streaming",
                      "load callback failed for asset");
  }
}

/// Reports the request in slot `index` when it is Ready or Failed, while
/// the queue mutex is already held.
bool report_terminal_unlocked(const AssetStreamingQueue *queue,
                              std::uint32_t index, TerminalLoad *out) noexcept {
  const LoadRequest &request = queue->requests[index];
  if (!request.occupied || ((request.state != LoadingState::Ready) &&
                            (request.state != LoadingState::Failed))) {
    return false;
  }
  out->handle = LoadHandle{index, request.generation};
  out->assetId = request.assetId;
  out->state = request.state;
  out->cookWriteTime = request.cookWriteTime;
  return true;
}

/// NativeThread entry adapter for streaming_worker_main.
void streaming_worker_entry(void *userData) noexcept;

/// Runs CPU-side load callbacks on the streaming worker thread.
void streaming_worker_main(AssetStreamingQueue *queue) noexcept {
  while (true) {
    std::uint32_t index = LoadHandle::kInvalid;
    AssetId assetId = kInvalidAssetId;
    char sourcePath[260]{};
    AssetLoadCallback loadCallback = nullptr;
    void *userData = nullptr;

    {
      std::unique_lock<std::mutex> lock(queue->mutex);
      queue->stateChanged.wait(lock, [&]() noexcept {
        return queue->workerStopRequested ||
               (find_worker_job_unlocked(queue) != LoadHandle::kInvalid);
      });

      if (queue->workerStopRequested) {
        return;
      }

      index = find_worker_job_unlocked(queue);
      if (index == LoadHandle::kInvalid) {
        continue;
      }

      LoadRequest &request = queue->requests[index];
      request.loadInProgress = true;
      assetId = request.assetId;
      std::memcpy(sourcePath, request.sourcePath.data(),
                  request.sourcePath.size());
      sourcePath[sizeof(sourcePath) - 1U] = '\0';
      loadCallback = queue->loadCallback;
      userData = queue->callbackUserData;
    }

    WorkerResult result{};
    // Read before the load: a cook that lands while the file is read must
    // not pass for the one that was loaded.
    result.cookWriteTime = cooked_generation_write_time(sourcePath);
    result.loaded =
        (loadCallback != nullptr)
            ? loadCallback(assetId, sourcePath, &result.sizeBytes, userData)
            : true;

    {
      std::lock_guard<std::mutex> lock(queue->mutex);
      finish_worker_job_unlocked(queue, index, assetId, result);
    }
    queue->stateChanged.notify_all();
  }
}

void streaming_worker_entry(void *userData) noexcept {
  streaming_worker_main(static_cast<AssetStreamingQueue *>(userData));
}

} // namespace

// ---- Lifecycle ----

AssetStreamingQueue::~AssetStreamingQueue() noexcept {
  shutdown_asset_streaming(this);
}

bool initialize_asset_streaming(AssetStreamingQueue *queue) noexcept {
  return initialize_asset_streaming(queue, core::production_thread_ops());
}

bool initialize_asset_streaming(AssetStreamingQueue *queue,
                                const core::ThreadOps &threadOps) noexcept {
  if (queue == nullptr) {
    return false;
  }

  engine::core::cvar_register_int("asset.streaming_budget_mb", 256,
                                  "Max memory (MB) for in-flight asset loads");
  engine::core::cvar_register_int("asset.max_uploads_per_frame", 8,
                                  "Max GPU uploads per frame");
  engine::core::cvar_register_int(
      "asset.cache_size_mb", 512,
      "Max cached asset memory (MB) before LRU eviction");

  shutdown_asset_streaming(queue);
  {
    std::lock_guard<std::mutex> lock(queue->mutex);
    reset_requests_unlocked(queue);
    queue->workerStopRequested = false;
    queue->workerRunning = true;
  }

  // Spawn through NativeThread so an OS refusal rolls the worker set
  // back instead of terminating the no-exception build.
  for (std::size_t i = 0U; i < queue->workerThreads.size(); ++i) {
    if ((threadOps.spawn == nullptr) ||
        !threadOps.spawn(&queue->workerThreads[i], &streaming_worker_entry,
                         queue)) {
      core::log_message(core::LogLevel::Error, "asset_streaming",
                        "worker thread creation failed — rolling back");
      {
        std::lock_guard<std::mutex> lock(queue->mutex);
        queue->workerStopRequested = true;
      }
      queue->stateChanged.notify_all();
      for (std::size_t j = 0U; j < i; ++j) {
        queue->workerThreads[j].join();
      }
      std::lock_guard<std::mutex> lock(queue->mutex);
      queue->workerRunning = false;
      return false;
    }
  }
  return true;
}

/// Shuts down the owning system for asset streaming.
void shutdown_asset_streaming(AssetStreamingQueue *queue) noexcept {
  if (queue == nullptr) {
    return;
  }

  {
    std::lock_guard<std::mutex> lock(queue->mutex);
    queue->workerStopRequested = true;
  }
  queue->stateChanged.notify_all();

  for (core::NativeThread &workerThread : queue->workerThreads) {
    if (workerThread.joinable()) {
      workerThread.join();
    }
  }

  {
    std::lock_guard<std::mutex> lock(queue->mutex);
    reset_requests_unlocked(queue);
    queue->workerRunning = false;
    queue->workerStopRequested = false;
  }
  queue->stateChanged.notify_all();
}

// ---- Request management ----

LoadHandle load_asset_async(AssetStreamingQueue *queue, AssetId id,
                            const char *sourcePath, LoadPriority priority,
                            core::Status *outStatus) noexcept {
  core::Status ignored{};
  core::Status &status = (outStatus != nullptr) ? *outStatus : ignored;
  status = core::Status::ok();
  if ((queue == nullptr) || (id == kInvalidAssetId)) {
    core::log_message(core::LogLevel::Error, "streaming",
                      "load_asset_async: null queue or invalid id");
    status = core::Status::fail(core::FailureKind::InvalidArgument);
    return kInvalidLoadHandle;
  }
  if ((sourcePath != nullptr) &&
      (std::strlen(sourcePath) >= sizeof(LoadRequest::sourcePath))) {
    core::log_message(core::LogLevel::Error, "streaming",
                      "load_asset_async: source path too long; rejected");
    status = core::Status::fail(core::FailureKind::InvalidArgument, 1U);
    return kInvalidLoadHandle;
  }

  std::lock_guard<std::mutex> lock(queue->mutex);

  std::uint32_t failedMatch = LoadHandle::kInvalid;
  for (std::uint32_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
    if (!queue->requests[i].occupied || (queue->requests[i].assetId != id)) {
      continue;
    }
    if (queue->requests[i].state != LoadingState::Failed) {
      if (static_cast<std::uint8_t>(priority) >
          static_cast<std::uint8_t>(queue->requests[i].priority)) {
        queue->requests[i].priority = priority;
      }
      return LoadHandle{i, queue->requests[i].generation};
    }
    if (failedMatch == LoadHandle::kInvalid) {
      failedMatch = i;
    }
  }

  std::uint32_t slot = failedMatch;
  if (slot == LoadHandle::kInvalid) {
    slot = find_free_request(queue);
    if (slot == LoadHandle::kInvalid) {
      core::log_message(core::LogLevel::Error, "streaming",
                        "load_asset_async: queue full");
      status = core::Status::fail(core::FailureKind::CapacityExhausted);
      return kInvalidLoadHandle;
    }
    ++queue->count;
  } else {
    reset_request_unlocked(queue, slot);
  }

  LoadRequest &req = queue->requests[slot];
  req.assetId = id;
  write_path(&req.sourcePath, sourcePath);
  req.priority = priority;
  req.state = LoadingState::Queued;
  req.enqueueOrdinal = queue->nextEnqueueOrdinal++;
  req.occupied = true;
  queue->stateChanged.notify_all();

  return LoadHandle{slot, req.generation};
}

/// Advances this system for the current frame or tick for load priority.
bool update_load_priority(AssetStreamingQueue *queue, LoadHandle handle,
                          LoadPriority newPriority) noexcept {
  if ((queue == nullptr) || !handle.valid()) {
    return false;
  }

  std::lock_guard<std::mutex> lock(queue->mutex);
  if (!is_current_handle_unlocked(queue, handle)) {
    return false;
  }
  LoadRequest &req = queue->requests[handle.index];
  if (!req.occupied || (req.state != LoadingState::Queued)) {
    return false;
  }

  req.priority = newPriority;
  return true;
}

bool cancel_load(AssetStreamingQueue *queue, LoadHandle handle) noexcept {
  if ((queue == nullptr) || !handle.valid()) {
    return false;
  }

  std::lock_guard<std::mutex> lock(queue->mutex);
  if (!is_current_handle_unlocked(queue, handle)) {
    return false;
  }
  LoadRequest &req = queue->requests[handle.index];
  if (!req.occupied) {
    return false;
  }
  if (req.loadInProgress || req.uploadInProgress) {
    return false;
  }

  reset_request_unlocked(queue, handle.index);
  if (queue->count > 0U) {
    --queue->count;
  }
  queue->stateChanged.notify_all();
  return true;
}

bool release_load(AssetStreamingQueue *queue, LoadHandle handle) noexcept {
  if ((queue == nullptr) || !handle.valid()) {
    return false;
  }

  std::lock_guard<std::mutex> lock(queue->mutex);
  if (!is_current_handle_unlocked(queue, handle)) {
    return false;
  }
  LoadRequest &req = queue->requests[handle.index];
  if (!req.occupied) {
    return false;
  }
  if ((req.state != LoadingState::Ready) && (req.state != LoadingState::Failed)) {
    return false;
  }

  reset_request_unlocked(queue, handle.index);
  if (queue->count > 0U) {
    --queue->count;
  }
  queue->stateChanged.notify_all();
  return true;
}

// ---- Polling ----

bool is_load_ready(const AssetStreamingQueue *queue,
                   LoadHandle handle) noexcept {
  if ((queue == nullptr) || !handle.valid()) {
    return false;
  }
  std::lock_guard<std::mutex> lock(queue->mutex);
  if (!is_current_handle_unlocked(queue, handle)) {
    return false;
  }
  const LoadRequest &req = queue->requests[handle.index];
  return req.occupied && (req.state == LoadingState::Ready);
}

LoadingState get_load_state(const AssetStreamingQueue *queue,
                            LoadHandle handle) noexcept {
  if ((queue == nullptr) || !handle.valid()) {
    return LoadingState::Failed;
  }
  std::lock_guard<std::mutex> lock(queue->mutex);
  if (!is_current_handle_unlocked(queue, handle)) {
    return LoadingState::Failed;
  }
  const LoadRequest &req = queue->requests[handle.index];
  if (!req.occupied) {
    return LoadingState::Failed;
  }
  return req.state;
}

LoadingState wait_for_load(const AssetStreamingQueue *queue, LoadHandle handle,
                           std::uint32_t timeoutMs) noexcept {
  if ((queue == nullptr) || !handle.valid()) {
    return LoadingState::Failed;
  }

  std::unique_lock<std::mutex> lock(queue->mutex);
  if (!is_current_handle_unlocked(queue, handle)) {
    return LoadingState::Failed;
  }
  const bool settled = queue->stateChanged.wait_for(
      lock, std::chrono::milliseconds(timeoutMs), [&]() noexcept {
        if (queue->workerStopRequested ||
            !is_current_handle_unlocked(queue, handle)) {
          return true;
        }
        const LoadRequest &request = queue->requests[handle.index];
        return !request.occupied || (request.state == LoadingState::Ready) ||
               (request.state == LoadingState::Failed);
      });
  if (!is_current_handle_unlocked(queue, handle)) {
    return LoadingState::Failed;
  }
  const LoadRequest &request = queue->requests[handle.index];
  if (!request.occupied) {
    return LoadingState::Failed;
  }
  if (!settled) {
    core::log_message(core::LogLevel::Error, "streaming",
                      "wait_for_load timed out; the main thread must pump "
                      "update_asset_streaming for a load to progress");
  }
  return request.state;
}

// ---- Per-frame processing ----

void begin_streaming_frame(AssetStreamingQueue *queue) noexcept {
  if (queue == nullptr) {
    return;
  }

  std::lock_guard<std::mutex> lock(queue->mutex);

  const int budgetMb = queue->streamingBudgetMbCvar.get_int(256);
  queue->streamingBudgetBytes =
      static_cast<std::uint64_t>(budgetMb > 0 ? budgetMb : 256) * 1024ULL *
      1024ULL;
  const int uploadsPerFrame = queue->maxUploadsPerFrameCvar.get_int(8);
  queue->maxUploadsPerFrame =
      uploadsPerFrame > 0 ? static_cast<std::uint32_t>(uploadsPerFrame) : 8U;

  queue->inflight_bytes_this_frame = 0ULL;
  queue->uploads_this_frame = 0U;
}

/// Advances streaming one frame: promotes finished loads to Ready (up to
/// the per-frame upload cap), then schedules queued requests onto idle
/// workers — the loaded byte size is only known after CPU IO finishes, so
/// the budget gate counts bytes already loaded and awaiting upload.
/// Completed/failed requests stay observable until callers retire their
/// terminal handles with release_load().
std::size_t update_asset_streaming(
    AssetStreamingQueue *queue,
    AssetLoadCallback loadCallback,
    AssetUploadCallback uploadCallback,
    void *userData) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  if (queue == nullptr) {
    return 0U;
  }

  std::size_t readyCount = 0U;

  {
    std::lock_guard<std::mutex> lock(queue->mutex);
    queue->loadCallback = loadCallback;
    queue->uploadCallback = uploadCallback;
    queue->callbackUserData = userData;
  }

  for (std::uint32_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
    AssetId assetId = kInvalidAssetId;
    AssetUploadCallback callback = nullptr;
    void *callbackUserData = nullptr;

    {
      std::lock_guard<std::mutex> lock(queue->mutex);
      if (queue->uploads_this_frame >= queue->maxUploadsPerFrame) {
        break;
      }

      LoadRequest &req = queue->requests[i];
      if (!req.occupied || (req.state != LoadingState::Uploading)) {
        continue;
      }
      // Pinned before the lock drops, mirroring loadInProgress on the
      // worker path: cancel_load must refuse the slot while the callback
      // below runs, or its completed side effects would be discarded by a
      // cancellation that reported success.
      req.uploadInProgress = true;
      assetId = req.assetId;
      callback = queue->uploadCallback;
      callbackUserData = queue->callbackUserData;
    }

    const bool uploaded =
        (callback != nullptr) ? callback(assetId, callbackUserData) : true;

    {
      std::lock_guard<std::mutex> lock(queue->mutex);
      LoadRequest &req = queue->requests[i];
      req.uploadInProgress = false;
      if (!req.occupied || (req.assetId != assetId) ||
          (req.state != LoadingState::Uploading)) {
        continue;
      }

      if (uploaded) {
        req.state = LoadingState::Ready;
        queue->inflight_bytes_this_frame += req.loadedSizeBytes;
        ++queue->uploads_this_frame;
        ++readyCount;
      } else {
        core::log_message(core::LogLevel::Error, "streaming",
                          "upload callback failed for asset");
        req.state = LoadingState::Failed;
      }
    }
    queue->stateChanged.notify_all();
  }

  {
    std::lock_guard<std::mutex> lock(queue->mutex);

    std::size_t activeLoads = active_load_count_unlocked(queue);
    const std::uint64_t pendingUploadBytes =
        pending_upload_bytes_unlocked(queue);
    const std::size_t budgetedLoads =
        budgeted_load_slots(queue->streamingBudgetBytes, pendingUploadBytes);
    bool scheduledAny = false;

    while (activeLoads < budgetedLoads) {
      const std::uint32_t idx = pick_highest_priority_queued(queue);
      if (idx == LoadHandle::kInvalid) {
        break;
      }

      LoadRequest &req = queue->requests[idx];
      req.state = LoadingState::Loading;
      ++activeLoads;
      scheduledAny = true;
    }

    if (scheduledAny) {
      queue->stateChanged.notify_all();
    }
  }


  return readyCount;
}

std::size_t pending_load_count(const AssetStreamingQueue *queue) noexcept {
  if (queue == nullptr) {
    return 0U;
  }

  std::lock_guard<std::mutex> lock(queue->mutex);
  std::size_t pending = 0U;
  for (std::size_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
    const LoadRequest &req = queue->requests[i];
    if (req.occupied && (req.state != LoadingState::Ready) &&
        (req.state != LoadingState::Failed)) {
      ++pending;
    }
  }
  return pending;
}

bool get_terminal_load(const AssetStreamingQueue *queue, LoadHandle handle,
                       TerminalLoad *out) noexcept {
  if ((queue == nullptr) || (out == nullptr) || !handle.valid()) {
    return false;
  }
  std::lock_guard<std::mutex> lock(queue->mutex);
  return is_current_handle_unlocked(queue, handle) &&
         report_terminal_unlocked(queue, handle.index, out);
}

std::size_t collect_terminal_loads(const AssetStreamingQueue *queue,
                                   TerminalLoad *out,
                                   std::size_t capacity) noexcept {
  if ((queue == nullptr) || (out == nullptr)) {
    return 0U;
  }
  std::lock_guard<std::mutex> lock(queue->mutex);
  std::size_t written = 0U;
  for (std::uint32_t i = 0U;
       (i < AssetStreamingQueue::kMaxRequests) && (written < capacity); ++i) {
    if (report_terminal_unlocked(queue, i, &out[written])) {
      ++written;
    }
  }
  return written;
}

} // namespace engine::content

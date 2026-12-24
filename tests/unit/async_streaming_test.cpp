// P1-M4-C unit tests — exercises the AssetStreamingQueue API in isolation
// without real IO or GL.

#include "engine/core/cvar.h"
#include "engine/content/asset_streaming.h"


#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>

#include "../cvar_int.h"
#include "../streaming_wait.h"
#include "../test_harness.h"

using namespace engine::content;

static engine::tests::TestContext g_tests;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    g_tests.check((cond), (msg));                                              \
  } while (false)

static AssetId make_id(std::uint64_t n) noexcept {
  return static_cast<AssetId>(n + 1U);
}

static bool ok_load(AssetId, const char *, std::uint64_t *outSz,
                    void *) noexcept {
  if (outSz != nullptr) {
    *outSz = 1024ULL;
  }
  return true;
}

static bool ok_upload(AssetId, void *) noexcept { return true; }

struct ConcurrentLoadProbe final {
  std::atomic<int> active{0};
  std::atomic<int> maxActive{0};
};

/// Records the highest value observed for a concurrent counter.
static void record_max(std::atomic<int> *target, int value) noexcept {
  int observed = target->load(std::memory_order_relaxed);
  while ((observed < value) &&
         !target->compare_exchange_weak(observed, value,
                                        std::memory_order_relaxed)) {
  }
}

static bool concurrent_load(AssetId, const char *, std::uint64_t *outSz,
                            void *userData) noexcept {
  auto *probe = static_cast<ConcurrentLoadProbe *>(userData);
  const int active =
      probe->active.fetch_add(1, std::memory_order_relaxed) + 1;
  record_max(&probe->maxActive, active);
  std::this_thread::sleep_for(std::chrono::milliseconds(40));
  probe->active.fetch_sub(1, std::memory_order_relaxed);
  if (outSz != nullptr) {
    *outSz = 1024ULL;
  }
  return true;
}

/// Advances the streaming queue until a handle reaches a terminal state.
static void pump_until_terminal(AssetStreamingQueue *queue, LoadHandle handle,
                                AssetLoadCallback loadCallback,
                                AssetUploadCallback uploadCallback,
                                void *userData) noexcept {
  for (std::size_t frame = 0U; frame < 128U; ++frame) {
    const LoadingState state = get_load_state(queue, handle);
    if ((state == LoadingState::Ready) || (state == LoadingState::Failed)) {
      return;
    }
    begin_streaming_frame(queue);
    static_cast<void>(
        update_asset_streaming(queue, loadCallback, uploadCallback, userData));
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

// --- Basic queue and poll ---
static void test_basic_queue_poll() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  LoadHandle h = load_asset_async(queue.get(), make_id(0), "test.mesh",
                                  LoadPriority::Normal);
  CHECK(h.valid(), "handle valid");
  CHECK(!is_load_ready(queue.get(), h), "not ready before processing");
  CHECK(get_load_state(queue.get(), h) == LoadingState::Queued, "queued");

  pump_until_terminal(queue.get(), h, &ok_load, &ok_upload, nullptr);
  CHECK(is_load_ready(queue.get(), h), "ready after processing");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

// --- Dedup: queuing the same asset twice returns the same handle ---
static void test_dedup() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  LoadHandle h1 =
      load_asset_async(queue.get(), make_id(0), "a.mesh", LoadPriority::Low);
  LoadHandle h2 =
      load_asset_async(queue.get(), make_id(0), "a.mesh", LoadPriority::High);
  CHECK(h1 == h2, "same handle for duplicate");
  // Priority should have been upgraded.
  CHECK(pending_load_count(queue.get()) == 1U, "only 1 pending");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

// --- Loading states transition correctly ---
static void test_state_transitions() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  // With null callbacks, auto-advances: Queued → Loading → Uploading → Ready.
  LoadHandle h =
      load_asset_async(queue.get(), make_id(0), "s.mesh", LoadPriority::Normal);
  CHECK(get_load_state(queue.get(), h) == LoadingState::Queued,
        "starts queued");

  pump_until_terminal(queue.get(), h, nullptr, nullptr, nullptr);
  CHECK(get_load_state(queue.get(), h) == LoadingState::Ready,
        "ready with null callbacks");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

// --- Failed load callback ---
static void test_load_failure() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  // Callback always fails.
  auto fail_load = [](AssetId, const char *, std::uint64_t *,
                      void *) noexcept -> bool { return false; };

  LoadHandle h = load_asset_async(queue.get(), make_id(0), "bad.mesh",
                                  LoadPriority::Normal);

  pump_until_terminal(queue.get(), h, +fail_load, &ok_upload, nullptr);
  CHECK(get_load_state(queue.get(), h) == LoadingState::Failed,
        "marked failed");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

static void test_release_terminal_requests() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  LoadHandle ready = load_asset_async(queue.get(), make_id(0), "ready.mesh",
                                      LoadPriority::Normal);
  pump_until_terminal(queue.get(), ready, &ok_load, &ok_upload, nullptr);
  CHECK(is_load_ready(queue.get(), ready), "ready request completed");
  CHECK(release_load(queue.get(), ready), "release ready request");
  CHECK(queue->count == 0U, "ready release decrements queue count");
  CHECK(!release_load(queue.get(), ready), "cannot release twice");

  auto fail_load = [](AssetId, const char *, std::uint64_t *,
                      void *) noexcept -> bool { return false; };

  LoadHandle failed = load_asset_async(queue.get(), make_id(1), "failed.mesh",
                                       LoadPriority::Normal);
  pump_until_terminal(queue.get(), failed, +fail_load, &ok_upload, nullptr);
  CHECK(get_load_state(queue.get(), failed) == LoadingState::Failed,
        "failed request reached terminal state");
  CHECK(release_load(queue.get(), failed), "release failed request");
  CHECK(queue->count == 0U, "failed release decrements queue count");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

static void test_release_reuses_terminal_slots() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  {
    std::lock_guard<std::mutex> lock(queue->mutex);
    for (std::uint32_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
      LoadRequest &request = queue->requests[i];
      request.assetId = make_id(i);
      request.state = LoadingState::Ready;
      request.occupied = true;
    }
    queue->count = AssetStreamingQueue::kMaxRequests;
  }

  engine::core::Status fullStatus{};
  const LoadHandle full =
      load_asset_async(queue.get(), make_id(AssetStreamingQueue::kMaxRequests),
                       "overflow.mesh", LoadPriority::Normal, &fullStatus);
  CHECK(!full.valid(), "full terminal queue rejects new request");
  CHECK(fullStatus.kind == engine::core::FailureKind::CapacityExhausted,
        "the rejection names the full queue");
  engine::core::Status nullStatus{};
  CHECK(!load_asset_async(nullptr, make_id(1U), "x.mesh", LoadPriority::Normal,
                          &nullStatus)
             .valid() &&
            (nullStatus.kind == engine::core::FailureKind::InvalidArgument),
        "a null queue is named as an invalid argument");

  for (std::uint32_t i = 0U; i < AssetStreamingQueue::kMaxRequests; ++i) {
    CHECK(release_load(queue.get(), LoadHandle{i, queue->requests[i].generation}),
          "release terminal slot");
  }
  CHECK(queue->count == 0U, "all terminal slots released");

  LoadHandle reused =
      load_asset_async(queue.get(), make_id(AssetStreamingQueue::kMaxRequests),
                       "reused.mesh", LoadPriority::Normal);
  CHECK(reused.valid(), "released terminal slots can be reused");
  CHECK(cancel_load(queue.get(), reused), "cleanup reused queued request");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

static void test_stale_handles_do_not_alias_reused_slots() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  LoadHandle original =
      load_asset_async(queue.get(), make_id(0), "original.mesh",
                       LoadPriority::Normal);
  pump_until_terminal(queue.get(), original, &ok_load, &ok_upload, nullptr);
  CHECK(is_load_ready(queue.get(), original), "original request ready");
  CHECK(release_load(queue.get(), original), "release original request");

  LoadHandle reused =
      load_asset_async(queue.get(), make_id(1), "reused.mesh",
                       LoadPriority::Normal);
  CHECK(reused.valid(), "reused request valid");
  CHECK(reused.index == original.index, "released slot reused");
  CHECK(reused.generation != original.generation, "generation changed");

  CHECK(!is_load_ready(queue.get(), original), "stale handle not ready");
  CHECK(get_load_state(queue.get(), original) == LoadingState::Failed,
        "stale handle reports failed state");
  CHECK(!cancel_load(queue.get(), original), "stale handle cannot cancel");
  CHECK(!release_load(queue.get(), original), "stale handle cannot release");
  CHECK(engine::tests::wait_for_load(queue.get(), original) ==
            LoadingState::Failed,
        "stale handle wait reports failed state");

  CHECK(cancel_load(queue.get(), reused), "current reused handle still works");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

static void test_upload_cap_clamps_non_positive_values() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  engine::tests::set_cvar_int("asset.max_uploads_per_frame", -1);
  begin_streaming_frame(queue.get());
  CHECK(queue->maxUploadsPerFrame == 8U, "negative upload cap uses default");

  engine::tests::set_cvar_int("asset.max_uploads_per_frame", 0);
  begin_streaming_frame(queue.get());
  CHECK(queue->maxUploadsPerFrame == 8U, "zero upload cap uses default");

  engine::tests::set_cvar_int("asset.max_uploads_per_frame", 3);
  begin_streaming_frame(queue.get());
  CHECK(queue->maxUploadsPerFrame == 3U, "positive upload cap applied");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

// --- Pending count tracking ---
static void test_pending_count() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  CHECK(pending_load_count(queue.get()) == 0U, "initially 0");

  load_asset_async(queue.get(), make_id(0), "a.mesh", LoadPriority::Normal);
  load_asset_async(queue.get(), make_id(1), "b.mesh", LoadPriority::Normal);
  CHECK(pending_load_count(queue.get()) == 2U, "2 pending");

  for (std::size_t frame = 0U; frame < 128U; ++frame) {
    if (pending_load_count(queue.get()) == 0U) {
      break;
    }
    begin_streaming_frame(queue.get());
    static_cast<void>(
        update_asset_streaming(queue.get(), &ok_load, &ok_upload, nullptr));
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(pending_load_count(queue.get()) == 0U, "0 after processing");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

// --- Load callbacks must not execute inline on the frame thread. ---
//
// The load callback parks on a gate that the frame thread opens only after
// update_asset_streaming has returned. An update that ran the callback
// inline could not return before the gate opens, so the callback's bounded
// wait expires and records the violation; no elapsed time is measured or
// compared. The callback also records which thread ran it.
static std::atomic<bool> g_gateOpen{false};
static std::atomic<bool> g_gatedLoadRan{false};
static std::atomic<bool> g_gatedLoadOnFrameThread{false};
static std::atomic<bool> g_gatedLoadTimedOut{false};
static std::thread::id g_frameThreadId{};

static bool gated_load(AssetId, const char *, std::uint64_t *outSz,
                       void *) noexcept {
  g_gatedLoadOnFrameThread = (std::this_thread::get_id() == g_frameThreadId);
  g_gatedLoadRan = true;
  // Bounded by iteration count (about ten seconds of 1 ms sleeps), so an
  // inline execution fails the test rather than deadlocking it.
  std::size_t waits = 0U;
  while (!g_gateOpen.load(std::memory_order_acquire)) {
    if (++waits > 10000U) {
      g_gatedLoadTimedOut = true;
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (outSz != nullptr) {
    *outSz = 1024ULL;
  }
  return true;
}

static void test_load_callback_is_async() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  g_gateOpen = false;
  g_gatedLoadRan = false;
  g_gatedLoadOnFrameThread = false;
  g_gatedLoadTimedOut = false;
  g_frameThreadId = std::this_thread::get_id();

  LoadHandle h = load_asset_async(queue.get(), make_id(0), "gated.mesh",
                                  LoadPriority::Normal);
  begin_streaming_frame(queue.get());
  static_cast<void>(
      update_asset_streaming(queue.get(), &gated_load, &ok_upload, nullptr));
  // The gate is still closed here, so the load cannot have completed; an
  // inline load would have exhausted its wait before update returned.
  CHECK(!g_gatedLoadTimedOut,
        "update returned without running the load callback to completion");
  CHECK(!is_load_ready(queue.get(), h),
        "the load is still in flight when update returns");

  g_gateOpen.store(true, std::memory_order_release);
  pump_until_terminal(queue.get(), h, &gated_load, &ok_upload, nullptr);
  CHECK(is_load_ready(queue.get(), h), "gated load eventually ready");
  CHECK(g_gatedLoadRan, "the load callback ran");
  CHECK(!g_gatedLoadOnFrameThread, "the load callback ran off the frame thread");
  CHECK(!g_gatedLoadTimedOut, "the gate opened before the callback's wait expired");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

static void test_worker_pool_runs_concurrent_loads() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  ConcurrentLoadProbe probe{};
  LoadHandle handles[AssetStreamingQueue::kWorkerCount]{};
  for (std::size_t i = 0U; i < AssetStreamingQueue::kWorkerCount; ++i) {
    handles[i] =
        load_asset_async(queue.get(), make_id(i), "pool.mesh",
                         LoadPriority::Normal);
    CHECK(handles[i].valid(), "worker pool test handle valid");
  }

  begin_streaming_frame(queue.get());
  static_cast<void>(
      update_asset_streaming(queue.get(), &concurrent_load, &ok_upload,
                             &probe));

  for (std::size_t wait = 0U; wait < 200U; ++wait) {
    if (probe.maxActive.load(std::memory_order_relaxed) >= 2) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(probe.maxActive.load(std::memory_order_relaxed) >= 2,
        "worker pool runs load callbacks concurrently");

  bool allReady = false;
  for (std::size_t frame = 0U; frame < 128U; ++frame) {
    begin_streaming_frame(queue.get());
    static_cast<void>(
        update_asset_streaming(queue.get(), &concurrent_load, &ok_upload,
                               &probe));

    allReady = true;
    for (LoadHandle handle : handles) {
      if (!is_load_ready(queue.get(), handle)) {
        allReady = false;
        break;
      }
    }
    if (allReady) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(allReady, "worker pool requests eventually ready");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

// Waiting without any main-thread pump must time out with the request still
// non-terminal instead of deadlocking (audit M-07).
static void test_wait_without_pump_times_out() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  LoadHandle h = load_asset_async(queue.get(), make_id(0), "unpumped.mesh",
                                  LoadPriority::Normal);
  CHECK(h.valid(), "unpumped handle valid");
  CHECK(engine::tests::wait_for_load(queue.get(), h, 50U) ==
            LoadingState::Queued,
        "wait without pump returns queued state after timeout");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

// A terminal request satisfies the wait immediately with its final state.
static void test_wait_returns_terminal_state() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  LoadHandle h = load_asset_async(queue.get(), make_id(0), "terminal.mesh",
                                  LoadPriority::Normal);
  pump_until_terminal(queue.get(), h, &ok_load, &ok_upload, nullptr);
  CHECK(engine::tests::wait_for_load(queue.get(), h) == LoadingState::Ready,
        "wait on terminal request returns ready");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

// Shutdown must wake a blocked waiter; the test hangs on regression.
static void test_shutdown_wakes_waiter() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  LoadHandle h = load_asset_async(queue.get(), make_id(0), "waiter.mesh",
                                  LoadPriority::Normal);
  CHECK(h.valid(), "waiter handle valid");

  std::atomic<bool> waiterReturned{false};
  std::thread waiter([&]() noexcept {
    static_cast<void>(engine::tests::wait_for_load(queue.get(), h, 60000U));
    waiterReturned.store(true, std::memory_order_release);
  });

  for (std::size_t i = 0U; i < 50U; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  shutdown_asset_streaming(queue.get());
  waiter.join();
  CHECK(waiterReturned.load(std::memory_order_acquire),
        "shutdown released the blocked waiter");

  engine::core::shutdown_cvars();
}

/// Barrier state for the cancellation-vs-upload race: the upload callback
/// parks until released so cancellation can be attempted while the pump is
/// demonstrably inside the callback, outside the queue lock.
struct UploadGate final {
  std::atomic<bool> inCallback{false};
  std::atomic<bool> release{false};
  std::atomic<int> completedUploads{0};
};

static bool gated_upload(AssetId, void *userData) noexcept {
  auto *gate = static_cast<UploadGate *>(userData);
  gate->inCallback.store(true, std::memory_order_release);
  while (!gate->release.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }
  gate->completedUploads.fetch_add(1, std::memory_order_acq_rel);
  return true;
}

/// EXPECTATION (regression, audit #334): a request whose upload callback is
/// already running cannot be cancelled — a cancellation that succeeded there
/// would coexist with the callback's completed side effects (created GPU
/// objects nothing tracks or retires). The cancel must fail, the upload must
/// land as Ready, and the caller releases the slot through the terminal
/// path.
static void test_cancel_refused_while_upload_callback_runs() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  UploadGate gate{};
  LoadHandle h = load_asset_async(queue.get(), make_id(0), "gated.mesh",
                                  LoadPriority::Normal);
  CHECK(h.valid(), "gated handle valid");

  // First pump schedules the load; the worker moves the request to
  // Uploading on its own thread once ok_load returns.
  begin_streaming_frame(queue.get());
  static_cast<void>(
      update_asset_streaming(queue.get(), &ok_load, &gated_upload, &gate));
  for (std::size_t i = 0U;
       (i < 5000U) &&
       (get_load_state(queue.get(), h) != LoadingState::Uploading);
       ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(get_load_state(queue.get(), h) == LoadingState::Uploading,
        "request reached Uploading");

  // The pump blocks inside gated_upload on its own thread, so the main
  // thread can race cancel_load against the in-flight callback.
  std::thread pump([&]() noexcept {
    begin_streaming_frame(queue.get());
    static_cast<void>(
        update_asset_streaming(queue.get(), &ok_load, &gated_upload, &gate));
  });
  while (!gate.inCallback.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }

  const bool cancelled = cancel_load(queue.get(), h);
  CHECK(!cancelled, "cancel refused while the upload callback runs");
  CHECK(gate.completedUploads.load(std::memory_order_acquire) == 0,
        "cancel was decided before the upload completed");

  gate.release.store(true, std::memory_order_release);
  pump.join();

  CHECK(gate.completedUploads.load(std::memory_order_acquire) == 1,
        "upload side effect completed exactly once");
  CHECK(get_load_state(queue.get(), h) == LoadingState::Ready,
        "completed upload landed as Ready, not a reset slot");
  CHECK(release_load(queue.get(), h),
        "terminal release reclaims the slot after the refused cancel");

  engine::core::shutdown_cvars();
}

/// Runs this executable or test program.
/// Equal-priority requests are scheduled oldest first (#546). Selection used
/// to take the lowest slot index, and a freed low slot is the first one a
/// new request gets, so a request that landed in a high slot lost to every
/// newer request that reused a freed low one: under a churning scene it
/// could stay Queued until wait_for_load gave up. Driven without workers,
/// so a scheduled request stays Loading where the test can see it.
static void test_equal_priority_is_first_come_first_served() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  // One load slot a frame: the budget is below one unknown-size load.
  static_cast<void>(engine::core::cvar_register_int("asset.streaming_budget_mb",
                                                    256, "streaming budget"));
  CHECK(engine::tests::set_cvar_int("asset.streaming_budget_mb", 1),
        "the streaming budget allows one load at a time");

  const LoadHandle early = load_asset_async(queue.get(), make_id(900),
                                            "early.mesh", LoadPriority::Normal);
  const LoadHandle older = load_asset_async(queue.get(), make_id(901),
                                            "older.mesh", LoadPriority::Normal);
  // The first slot frees up again; the next request lands in it.
  CHECK(cancel_load(queue.get(), early), "the first request is cancelled");
  const LoadHandle newer = load_asset_async(queue.get(), make_id(902),
                                            "newer.mesh", LoadPriority::Normal);
  CHECK(newer.index < older.index,
        "the newer request reuses the lower, freed slot");

  begin_streaming_frame(queue.get());
  static_cast<void>(
      update_asset_streaming(queue.get(), nullptr, nullptr, nullptr));
  CHECK(get_load_state(queue.get(), older) == LoadingState::Loading,
        "the older request is scheduled first");
  CHECK(get_load_state(queue.get(), newer) == LoadingState::Queued,
        "the newer one waits its turn");

  // A higher priority still goes ahead of age.
  auto urgent = std::make_unique<AssetStreamingQueue>();
  const LoadHandle waiting = load_asset_async(
      urgent.get(), make_id(910), "waiting.mesh", LoadPriority::Normal);
  const LoadHandle critical = load_asset_async(
      urgent.get(), make_id(911), "critical.mesh", LoadPriority::Immediate);
  begin_streaming_frame(urgent.get());
  static_cast<void>(
      update_asset_streaming(urgent.get(), nullptr, nullptr, nullptr));
  CHECK(get_load_state(urgent.get(), critical) == LoadingState::Loading,
        "a higher priority is scheduled before an older request");
  CHECK(get_load_state(urgent.get(), waiting) == LoadingState::Queued,
        "the older, lower-priority request waits");
  engine::core::shutdown_cvars();
}

/// collect_terminal_loads reports exactly the Ready and Failed requests,
/// with handles release_load accepts, so the runtime retires terminal
/// requests without taking the queue's lock or walking its slots (#546).
static bool fail_named_bad(AssetId, const char *path, std::uint64_t *outSz,
                           void *) noexcept {
  if (outSz != nullptr) {
    *outSz = 1024ULL;
  }
  return (path == nullptr) || (std::strstr(path, "bad") == nullptr);
}

static void test_collect_terminal_loads() noexcept {
  engine::core::initialize_cvars();
  auto queue = std::make_unique<AssetStreamingQueue>();
  initialize_asset_streaming(queue.get());

  const LoadHandle good = load_asset_async(queue.get(), make_id(40),
                                           "good.mesh", LoadPriority::Normal);
  const LoadHandle bad = load_asset_async(queue.get(), make_id(41), "bad.mesh",
                                          LoadPriority::Normal);
  pump_until_terminal(queue.get(), good, &fail_named_bad, &ok_upload, nullptr);
  pump_until_terminal(queue.get(), bad, &fail_named_bad, &ok_upload, nullptr);
  // Queued after the others finished, and never pumped: not terminal.
  const LoadHandle waiting = load_asset_async(
      queue.get(), make_id(42), "waiting.mesh", LoadPriority::Normal);

  // Asked for by its handle, one request is reported the same way.
  TerminalLoad one{};
  CHECK(get_terminal_load(queue.get(), bad, &one) && (one.handle == bad) &&
            (one.assetId == make_id(41)) && (one.state == LoadingState::Failed),
        "a finished request is reported by its handle");
  CHECK(!get_terminal_load(queue.get(), waiting, &one) && (one.handle == bad),
        "one that still runs is not, and nothing is written");

  TerminalLoad terminals[4] = {};
  const std::size_t count = collect_terminal_loads(queue.get(), terminals, 4U);
  bool sawGood = false;
  bool sawBad = false;
  bool sawWaiting = false;
  for (std::size_t i = 0U; i < count; ++i) {
    sawGood = sawGood || ((terminals[i].assetId == make_id(40)) &&
                          (terminals[i].state == LoadingState::Ready));
    sawBad = sawBad || ((terminals[i].assetId == make_id(41)) &&
                        (terminals[i].state == LoadingState::Failed));
    sawWaiting = sawWaiting || (terminals[i].assetId == make_id(42));
  }
  CHECK((count == 2U) && sawGood && sawBad && !sawWaiting,
        "the Ready and the Failed request are reported, the queued one not");
  CHECK(collect_terminal_loads(queue.get(), terminals, 1U) == 1U,
        "the report stops at the caller's capacity");
  for (std::size_t i = 0U; i < count; ++i) {
    CHECK(release_load(queue.get(), terminals[i].handle),
          "a reported handle releases its request");
  }
  CHECK(collect_terminal_loads(queue.get(), terminals, 4U) == 0U,
        "nothing terminal is left once released");
  CHECK(!get_terminal_load(queue.get(), bad, &one) &&
            !get_terminal_load(queue.get(), kInvalidLoadHandle, &one),
        "nor does a handle report a request it no longer names");
  CHECK(get_load_state(queue.get(), waiting) == LoadingState::Queued ||
            get_load_state(queue.get(), waiting) == LoadingState::Loading,
        "the queued request is untouched");

  shutdown_asset_streaming(queue.get());
  engine::core::shutdown_cvars();
}

int main() {
  std::printf("=== Async Streaming Unit Tests ===\n");

  test_basic_queue_poll();
  test_collect_terminal_loads();
  test_equal_priority_is_first_come_first_served();
  test_dedup();
  test_state_transitions();
  test_load_failure();
  test_release_terminal_requests();
  test_release_reuses_terminal_slots();
  test_stale_handles_do_not_alias_reused_slots();
  test_upload_cap_clamps_non_positive_values();
  test_pending_count();
  test_load_callback_is_async();
  test_worker_pool_runs_concurrent_loads();
  test_wait_without_pump_times_out();
  test_wait_returns_terminal_state();
  test_shutdown_wakes_waiter();
  test_cancel_refused_while_upload_callback_runs();

  return g_tests.finish("Async Streaming Unit Tests");
}

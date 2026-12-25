// Implements the GPU profiler over whichever timers the render device has:
// its own per-pass ones, switched on while someone reads them, or a ring of
// timestamp queries written around the marked passes.

#include "engine/renderer/gpu_profiler.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/render_view.h"
#include "gpu_pass_scope.h"

#if defined(ENGINE_TEST_HOOKS)
#include "gpu_profiler_test_hooks.h"
#endif

namespace engine::renderer {

namespace {

constexpr std::size_t kPassCount = static_cast<std::size_t>(GpuPassId::Count);
constexpr std::size_t kFrameLag = 2U;
/// Frames one request keeps the device's pass timers on: half a second at 60
/// a second, so a window that skips a frame does not restart them.
constexpr std::uint32_t kRequestedFrames = 30U;

/// What the device calls the passes each mark covers (GpuPassLabel::pass),
/// by GpuPassId. A mark around a whole row of the frame pass table has the
/// row's own name (frame_pass_table.cpp), so the two are one row of times.
constexpr std::array<const char *, kPassCount> kPassNames{
    "forward path",  "tonemap",      "g-buffer",      "deferred path",
    "g-buffer view", "bloom",        "ssao",          "cascade shadows",
    "auto exposure", "spot shadows", "point shadows", "decals"};

struct QueryRange final {
  DeviceQueryHandle beginQuery{};
  DeviceQueryHandle endQuery{};
  bool submitted = false;
  bool beginIssued = false;
};

/// One ring slot: the query ranges a frame wrote plus whether that frame's
/// absent passes still have to be published. The published duration of a
/// pass is the value measured in the most recent frame the ring resolved,
/// and a pass that issued no queries in that frame publishes zero; the
/// flag makes that zeroing happen exactly once per frame written into the
/// slot, so a slot re-read while its GPU results are still pending cannot
/// keep overwriting a newer frame's measurement with an older absence.
struct QueryFrame final {
  std::array<QueryRange, kPassCount> ranges =
      std::array<QueryRange, kPassCount>();
  bool absentPassesPending = false;
};

struct GpuProfilerState final {
  bool initialized = false;
  bool supported = false;
  bool writeBlocked = false;
  std::size_t writeFrame = 0U;
  std::size_t readFrame = 0U;
  std::array<QueryFrame, kFrameLag> queryFrames{};
  /// What the queries measured, by pass.
  std::array<float, kPassCount> passDurationsMs{};
  /// The frames for which a device that times its own passes goes on doing so
  /// since the last request.
  std::uint32_t requestedFrames = 0U;
  core::CVarRef timesCvar{"r_gpu_times"};
  /// The label each open mark replaced, which its end puts back.
  std::array<GpuPassLabel, kPassCount> outerLabels =
      std::array<GpuPassLabel, kPassCount>();
#if defined(ENGINE_TEST_HOOKS)
  GpuProfilerDebugStats debugStats{};
#endif
};

GpuProfilerState g_gpuProfiler{};

#if defined(ENGINE_TEST_HOOKS)
void count_begin_mark(GpuPassId pass) noexcept {
  GpuProfilerDebugStats &stats = g_gpuProfiler.debugStats;
  stats.beginMarksScene += (pass == GpuPassId::Scene) ? 1U : 0U;
  stats.beginMarksTonemap += (pass == GpuPassId::Tonemap) ? 1U : 0U;
  stats.beginMarksGBuffer += (pass == GpuPassId::GBuffer) ? 1U : 0U;
}

void count_end_mark(GpuPassId pass) noexcept {
  GpuProfilerDebugStats &stats = g_gpuProfiler.debugStats;
  stats.endMarksScene += (pass == GpuPassId::Scene) ? 1U : 0U;
  stats.endMarksTonemap += (pass == GpuPassId::Tonemap) ? 1U : 0U;
  stats.endMarksGBuffer += (pass == GpuPassId::GBuffer) ? 1U : 0U;
}

void count_dropped_frame() noexcept {
  ++g_gpuProfiler.debugStats.droppedFrames;
}
#else
void count_begin_mark(GpuPassId) noexcept {}
void count_end_mark(GpuPassId) noexcept {}
void count_dropped_frame() noexcept {}
#endif

/// Maps a pass id to its slot; kPassCount marks an out-of-range id so
/// callers skip it instead of silently corrupting the Scene slot.
std::size_t pass_index(GpuPassId pass) noexcept {
  const std::size_t idx = static_cast<std::size_t>(pass);
  return (idx < kPassCount) ? idx : kPassCount;
}

/// Whether `dev` times its own passes, which makes the queries needless.
bool times_own_passes(const RenderDevice *dev) noexcept {
  return (dev != nullptr) && (dev->time_passes != nullptr) &&
         (dev->gpu_times != nullptr);
}

/// Keeps `dev`'s pass timers on while someone reads them, and off otherwise.
void switch_device_timers(const RenderDevice &dev) noexcept {
  const bool requested = g_gpuProfiler.requestedFrames > 0U;
  g_gpuProfiler.requestedFrames -= requested ? 1U : 0U;
  dev.time_passes(requested || g_gpuProfiler.timesCvar.get_bool(false));
}

/// What the pass `dev` opened as `label` took in the newest frame it
/// measured; 0 when that had none.
float device_pass_ms(const RenderDevice &dev,
                     const GpuPassLabel &label) noexcept {
  for (const GpuPassTime &time : dev.gpu_times().passes) {
    if ((std::strcmp(time.label.view, label.view) == 0) &&
        (std::strcmp(time.label.pass, label.pass) == 0)) {
      return time.lastMs;
    }
  }
  return 0.0F;
}

bool query_range_ready(const RenderDevice *dev,
                       const QueryRange &range) noexcept {
  if ((dev == nullptr) || !range.submitted ||
      (dev->timestamp_ready == nullptr)) {
    return false;
  }

  return dev->timestamp_ready(range.beginQuery) &&
         dev->timestamp_ready(range.endQuery);
}

void resolve_read_frame(const RenderDevice *dev) noexcept {
  if ((dev == nullptr) || (dev->timestamp_value == nullptr)) {
    return;
  }

  QueryFrame &frame = g_gpuProfiler.queryFrames[g_gpuProfiler.readFrame];
  const bool publishAbsences = frame.absentPassesPending;
  frame.absentPassesPending = false;
  for (std::size_t i = 0U; i < kPassCount; ++i) {
    QueryRange &range = frame.ranges[i];
    if (!range.submitted) {
      // The pass did not run in this frame, so its published duration is
      // zero rather than whatever an earlier frame measured; a range that
      // is submitted but not yet ready keeps the last value until it lands.
      if (publishAbsences) {
        g_gpuProfiler.passDurationsMs[i] = 0.0F;
      }
      continue;
    }
    if (!query_range_ready(dev, range)) {
      continue;
    }

    const std::uint64_t beginNs = dev->timestamp_value(range.beginQuery);
    const std::uint64_t endNs = dev->timestamp_value(range.endQuery);
    g_gpuProfiler.passDurationsMs[i] =
        (endNs > beginNs)
            ? static_cast<float>(static_cast<double>(endNs - beginNs) /
                                 1000000.0)
            : 0.0F;
    range.submitted = false;
  }
}

/// Releases `query` on `dev`, when there is one.
void release_query(const RenderDevice &dev, DeviceQueryHandle query) noexcept {
  if (query != kInvalidDeviceQuery) {
    dev.destroy_timestamp_query(query);
  }
}

/// Releases every query the ring holds.
void release_query_ring(const RenderDevice *dev) noexcept {
  if ((dev == nullptr) || (dev->destroy_timestamp_query == nullptr)) {
    return;
  }
  for (QueryFrame &frame : g_gpuProfiler.queryFrames) {
    for (QueryRange &range : frame.ranges) {
      release_query(*dev, range.beginQuery);
      release_query(*dev, range.endQuery);
      range = QueryRange{};
    }
  }
}

/// Whether `dev` has timestamp queries to fill the ring with; logs why not.
bool has_timestamp_queries(const RenderDevice *dev) noexcept {
  if ((dev == nullptr) || !dev->caps.timestampQueries) {
    // Not a fault: the null device draws nothing there is to time. Said
    // once, at Trace, naming the device.
    char message[160] = {};
    std::snprintf(message, sizeof(message),
                  "GPU profiler: the %s render device exposes no timestamp "
                  "queries; per-pass GPU timings read 0",
                  (dev != nullptr) ? dev->name : "absent");
    core::log_message(core::LogLevel::Trace, "renderer", message);
    return false;
  }
  if ((dev->create_timestamp_query == nullptr) ||
      (dev->destroy_timestamp_query == nullptr) ||
      (dev->write_timestamp == nullptr) ||
      (dev->timestamp_ready == nullptr) ||
      (dev->timestamp_value == nullptr)) {
    // A device that claims the capability without the entries is a
    // backend defect, not a fallback.
    core::log_message(core::LogLevel::Warning, "renderer",
                      "GPU profiler unavailable: the device reports "
                      "timestamp queries but lacks their entry points");
    return false;
  }
  return true;
}

/// Creates the ring's queries on `dev`; false, with none kept, when it has
/// no timestamp queries or refuses one.
bool create_query_ring(const RenderDevice *dev) noexcept {
  if (!has_timestamp_queries(dev)) {
    return false;
  }
  for (QueryFrame &frame : g_gpuProfiler.queryFrames) {
    for (QueryRange &range : frame.ranges) {
      range.beginQuery = dev->create_timestamp_query();
      range.endQuery = dev->create_timestamp_query();
      if ((range.beginQuery == kInvalidDeviceQuery) ||
          (range.endQuery == kInvalidDeviceQuery)) {
        core::log_message(
            core::LogLevel::Warning, "renderer",
            "GPU profiler disabled: failed to allocate query objects");
        release_query_ring(dev);
        return false;
      }
    }
  }
  return true;
}

} // namespace

bool initialize_gpu_profiler() noexcept {
  if (g_gpuProfiler.initialized) {
    return true;
  }

  g_gpuProfiler = GpuProfilerState{};
  core::cvar_register_bool("r_gpu_times", false,
                           "Time every pass on the GPU, for gpu_times and the "
                           "Profiler window; costs a little GPU time itself");
  const RenderDevice *dev = render_device();
  g_gpuProfiler.supported = !times_own_passes(dev) && create_query_ring(dev);
  g_gpuProfiler.initialized = true;
  return true;
}

void shutdown_gpu_profiler() noexcept {
  release_query_ring(render_device());
  g_gpuProfiler = GpuProfilerState{};
}

void gpu_profiler_begin_frame() noexcept {
  if (!g_gpuProfiler.initialized) {
    static_cast<void>(initialize_gpu_profiler());
  }

  const RenderDevice *dev = render_device();
  if (times_own_passes(dev)) {
    switch_device_timers(*dev);
    return;
  }
  if (!g_gpuProfiler.supported) {
    return;
  }

  resolve_read_frame(dev);

  g_gpuProfiler.writeFrame = (g_gpuProfiler.writeFrame + 1U) % kFrameLag;
  g_gpuProfiler.readFrame = (g_gpuProfiler.writeFrame + 1U) % kFrameLag;

  QueryFrame &writeSlot = g_gpuProfiler.queryFrames[g_gpuProfiler.writeFrame];
  bool unresolved = false;
  for (const QueryRange &range : writeSlot.ranges) {
    unresolved = unresolved || range.submitted;
  }
  g_gpuProfiler.writeBlocked = unresolved;
  if (unresolved) {
    count_dropped_frame();
    return;
  }
  for (QueryRange &range : writeSlot.ranges) {
    range.submitted = false;
    range.beginIssued = false;
  }
  writeSlot.absentPassesPending = true;
}

void gpu_profiler_begin_pass(GpuPassId pass) noexcept {
  count_begin_mark(pass);
  const std::size_t idx = pass_index(pass);
  if (idx >= kPassCount) {
    return;
  }
  const RenderDevice *dev = render_device();
  g_gpuProfiler.outerLabels[idx] =
      label_device_passes(dev, {nullptr, kPassNames[idx]});
  if (!g_gpuProfiler.supported || g_gpuProfiler.writeBlocked ||
      (dev == nullptr) || (dev->write_timestamp == nullptr)) {
    return;
  }

  QueryRange &range =
      g_gpuProfiler.queryFrames[g_gpuProfiler.writeFrame].ranges[idx];
  dev->write_timestamp(range.beginQuery);
  range.beginIssued = true;
}

void gpu_profiler_end_pass(GpuPassId pass) noexcept {
  count_end_mark(pass);
  const std::size_t idx = pass_index(pass);
  if (idx >= kPassCount) {
    return;
  }
  const RenderDevice *dev = render_device();
  static_cast<void>(label_device_passes(dev, g_gpuProfiler.outerLabels[idx]));
  if (!g_gpuProfiler.supported || g_gpuProfiler.writeBlocked ||
      (dev == nullptr) || (dev->write_timestamp == nullptr)) {
    return;
  }

  QueryRange &range =
      g_gpuProfiler.queryFrames[g_gpuProfiler.writeFrame].ranges[idx];
  if (!range.beginIssued) {
    return;
  }
  dev->write_timestamp(range.endQuery);
  range.submitted = true;
}

float gpu_profiler_pass_ms(GpuPassId pass, RenderViewId view) noexcept {
  const std::size_t idx = pass_index(pass);
  if (idx >= kPassCount) {
    return 0.0F;
  }
  const RenderDevice *dev = render_device();
  return times_own_passes(dev)
             ? device_pass_ms(*dev, {render_view_name(render_view_index(view)),
                                     kPassNames[idx]})
             : g_gpuProfiler.passDurationsMs[idx];
}

bool gpu_profiler_supported() noexcept {
  return g_gpuProfiler.initialized &&
         (g_gpuProfiler.supported ||
          (gpu_profiler_times().state == GpuTimesState::Measured));
}

void gpu_profiler_request_times() noexcept {
  g_gpuProfiler.requestedFrames = kRequestedFrames;
}

GpuTimes gpu_profiler_times() noexcept {
  const RenderDevice *dev = render_device();
  return times_own_passes(dev) ? dev->gpu_times() : GpuTimes{};
}

#if defined(ENGINE_TEST_HOOKS)
GpuProfilerDebugStats gpu_profiler_debug_stats() noexcept {
  return g_gpuProfiler.debugStats;
}
#endif

} // namespace engine::renderer

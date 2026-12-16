// Declares the GPU profiler: per-pass GPU timings read back through the
// render device's timestamp queries. A device without timestamp queries
// (the bgfx backend exposes none in its model; bgfx keeps per-view GPU
// timers that this profiler does not read yet) reports the profiler
// unsupported once at Trace, and every per-pass timing then reads 0.

#pragma once

#include <cstdint>

namespace engine::renderer {

/// Enumerates gpu pass id values used by the engine.
enum class GpuPassId : std::uint8_t {
  Scene = 0U,
  Tonemap = 1U,
  GBuffer = 2U,
  DeferredLighting = 3U,
  GBufferDebug = 4U,
  Bloom = 5U,
  SSAO = 6U,
  ShadowMap = 7U,
  AutoExposure = 8U,
  SpotShadowMap = 9U,
  PointShadowMap = 10U,
  Decals = 11U,
  Count = 12U,
};

/// Query-pool bookkeeping counters for debugging the GPU profiler.
/// droppedFrames counts frames whose timing was skipped because the query
/// ring slot still held unresolved GPU results.
struct GpuProfilerDebugStats final {
  std::uint64_t beginMarksScene = 0U;
  std::uint64_t endMarksScene = 0U;
  std::uint64_t beginMarksTonemap = 0U;
  std::uint64_t endMarksTonemap = 0U;
  std::uint64_t beginMarksGBuffer = 0U;
  std::uint64_t endMarksGBuffer = 0U;
  std::uint64_t droppedFrames = 0U;
};

/// Initializes the owning system for gpu profiler.
bool initialize_gpu_profiler() noexcept;
/// Shuts down the owning system for gpu profiler.
void shutdown_gpu_profiler() noexcept;
/// Rotates timestamp query buffers at frame start.
void gpu_profiler_begin_frame() noexcept;
/// Issues the begin timestamp for a pass.
void gpu_profiler_begin_pass(GpuPassId pass) noexcept;
/// Issues the end timestamp for a pass.
void gpu_profiler_end_pass(GpuPassId pass) noexcept;
/// Duration of the pass in ms as measured in the most recent frame whose
/// results the ring resolved: 0 until results land, and 0 again once a
/// frame in which the pass issued no queries resolves, so a pass that stops
/// running (a disabled effect, a reused shadow cache, no lights of its kind)
/// never keeps reporting its last measurement.
float gpu_profiler_pass_ms(GpuPassId pass) noexcept;
/// True when the render device measures GPU pass times: it exposes
/// timestamp queries and the profiler initialized them. False before
/// initialization and on a device without them, where every pass reads 0.
bool gpu_profiler_supported() noexcept;
/// Snapshot of the profiler bookkeeping counters.
GpuProfilerDebugStats gpu_profiler_debug_stats() noexcept;

} // namespace engine::renderer

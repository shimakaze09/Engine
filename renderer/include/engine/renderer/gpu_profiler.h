// Declares the GPU profiler: the GPU time of each pass a frame draws. A
// device that times its own passes (RenderDevice::time_passes, the bgfx
// backend's) does so while r_gpu_times is set or a window asks for the
// times, and reports every pass by its label (gpu_times.h). One with
// timestamp queries instead has them written around the passes marked here.
// One with neither is unsupported, said once at Trace. Every timing that is
// not measured reads 0. Render thread only.

#pragma once

#include "engine/renderer/gpu_times.h"
#include "engine/renderer/render_view.h"

#include <cstdint>

namespace engine::renderer {

/// The passes marked with gpu_profiler_begin_pass and gpu_profiler_end_pass,
/// whose times are read by id.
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

/// Registers r_gpu_times and readies the profiler for the render device in
/// use, if any. Always true: a device that times nothing is no failure.
bool initialize_gpu_profiler() noexcept;
/// Releases the timestamp queries and forgets what was measured.
void shutdown_gpu_profiler() noexcept;
/// Starts a frame, before the first of its passes: turns the device's pass
/// timers on or off as r_gpu_times and gpu_profiler_request_times say, or
/// takes the timestamp queries whose results are in.
void gpu_profiler_begin_frame() noexcept;
/// Marks the start of `pass`: what the device opens from here on is labeled
/// and timed as it.
void gpu_profiler_begin_pass(GpuPassId pass) noexcept;
/// Marks the end of `pass`, which gpu_profiler_begin_pass started.
void gpu_profiler_end_pass(GpuPassId pass) noexcept;
/// Duration of `view`'s `pass` in ms, as measured in the most recent frame
/// whose results are in: 0 until results land, and 0 again once a frame in
/// which the pass did not run is measured, so a pass that stops running (a
/// disabled effect, a reused shadow cache, no lights of its kind) never keeps
/// reporting its last measurement. Timestamp queries tell no views apart:
/// with them it is that of the last view to run the pass.
float gpu_profiler_pass_ms(GpuPassId pass,
                           RenderViewId view = RenderViewId::Game) noexcept;
/// True while the profiler measures GPU pass times: the device exposes
/// timestamp queries and the profiler initialized them, or its own timers
/// have measured a frame. False before initialization, on a device with
/// neither, and while nobody asks for the times, where every pass reads 0.
bool gpu_profiler_supported() noexcept;

/// Keeps the device's pass timers on for the next half second of frames, as
/// r_gpu_times does for good. A window that shows the times calls it on each
/// frame it draws.
void gpu_profiler_request_times() noexcept;
/// The GPU time of the frame and of every label its passes opened under, in
/// every view; Unsupported without a device that times its own passes. Its
/// rows are valid until the next present_render_device.
GpuTimes gpu_profiler_times() noexcept;

} // namespace engine::renderer

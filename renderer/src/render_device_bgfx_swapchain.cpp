// Keeps the bgfx swapchain in step with the window at the start of each
// frame and reports its state to the renderer through the device table:
// the back buffer's size and whether the frame applies a reset; and
// records and reports what each frame did: its passes, binds, parameter
// uploads and draws, and the GPU memory the driver counted.

#include "render_device_bgfx_swapchain.h"

#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "render_device_bgfx_capture.h"
#include "render_device_bgfx_context.h"

#include <algorithm>
#include <cstdio>

namespace engine::renderer::bgfx_backend {

namespace {

/// Takes the driver's own count of GPU memory, which bgfx asks for at each
/// submit and gives as a negative one where the backend has none.
void record_driver_memory(DeviceDebugStats &stats) noexcept {
  const bgfx::Stats &frame = *bgfx::getStats();
  const bool known = (frame.gpuMemoryUsed >= 0) && (frame.gpuMemoryMax > 0);
  stats.driverMemoryBytes =
      known ? static_cast<std::uint64_t>(frame.gpuMemoryUsed) : 0U;
  stats.driverMemoryBudgetBytes =
      known ? static_cast<std::uint64_t>(frame.gpuMemoryMax) : 0U;
}

} // namespace

void bgfx_begin_frame() noexcept {
  BgfxDeviceContext &ctx = device_context();
  // The reset goes here, before the frame's first bind: bgfx::reset points
  // every view back at the back buffer, so a reset issued while a frame's
  // views are claimed sends each of its passes there and leaves their
  // targets unwritten. Whatever is rendered once and then cached (the
  // shadow cascades, the BRDF lookup) would keep the missing result.
  //
  // Resetting at the start of the frame, not after the last one, means the
  // whole frame records at the window's current size. Vulkan's swapchain
  // takes the window's size whenever bgfx recreates it, whatever the
  // engine asked for, so a frame recorded at a stale size can be presented
  // into a back buffer that already has the new one.
  ctx.frameAppliesReset = false;
  int width = 0;
  int height = 0;
  core::render_drawable_size(&width, &height);
  const bool vsync = (ctx.vsyncCvar.get_int(1) != 0);
  const bool resized = (width > 0) && (height > 0) &&
                       ((width != ctx.backBufferWidth) ||
                        (height != ctx.backBufferHeight));
  if (!resized && (vsync == ctx.backBufferVsync)) {
    return;
  }
  if (resized) {
    drop_held_captures_for_resize();
    ctx.backBufferWidth = width;
    ctx.backBufferHeight = height;
  }
  ctx.backBufferVsync = vsync;
  bgfx::reset(static_cast<std::uint32_t>(ctx.backBufferWidth),
              static_cast<std::uint32_t>(ctx.backBufferHeight),
              bgfx_detail::bgfx_reset_flags(vsync));
  // What the frame applying a reset renders off screen has been seen not
  // to land on Direct3D 12, so the frame says so (frame_applies_reset) and
  // work that renders once and keeps its result renders again later.
  ctx.frameAppliesReset = true;
  char message[96] = {};
  std::snprintf(message, sizeof(message), "swapchain reset to %dx%d, vsync %s",
                ctx.backBufferWidth, ctx.backBufferHeight,
                vsync ? "on" : "off");
  core::log_message(core::LogLevel::Trace, "render_device", message);
}

void bgfx_back_buffer_size(std::int32_t *width, std::int32_t *height) noexcept {
  const BgfxDeviceContext &ctx = device_context();
  if (width != nullptr) {
    *width = ctx.backBufferWidth;
  }
  if (height != nullptr) {
    *height = ctx.backBufferHeight;
  }
}

bool bgfx_frame_applies_reset() noexcept {
  return device_context().frameAppliesReset;
}

std::uint32_t bgfx_frame_passes_free() noexcept {
  return kMaxFrameViews - device_context().viewsUsed;
}

void record_frame_stats() noexcept {
  BgfxDeviceContext &ctx = device_context();
  // View 0 is the frame's own, claimed by no pass.
  const std::uint32_t passes = (ctx.viewsUsed > 1U) ? ctx.viewsUsed - 1U : 0U;
  ctx.stats.framePasses = passes;
  ctx.stats.peakFramePasses = std::max(ctx.stats.peakFramePasses, passes);
  ctx.stats.frameBinds = ctx.frameBinds;
  ctx.stats.frameParamUploads = ctx.frameParamUploads;
  ctx.stats.frameDraws = ctx.frameDraws;
  ctx.stats.framePipelines =
      static_cast<std::uint32_t>(ctx.framePipelineKeys.size());
  const PipelineCacheCounts pipelines = ctx.pipelineCache.counts();
  ctx.stats.pipelinesReused = pipelines.reused;
  ctx.stats.pipelinesCompiled = pipelines.compiled;
  record_driver_memory(ctx.stats);
  ctx.framePipelineKeys.clear();
  ctx.frameBinds = 0U;
  ctx.frameParamUploads = 0U;
  ctx.frameDraws = 0U;
}

DeviceDebugStats bgfx_debug_stats() noexcept { return device_context().stats; }

} // namespace engine::renderer::bgfx_backend

// Implements the console commands an agent reads the render device's
// budgets with (decision 0027): gpu_times, how long the GPU took over the
// last frames and over each pass in them; gpu_memory, how many textures the
// device held at the end of the last frame, render targets' included, and
// their bytes by the renderer's account of each one's format and size, the
// same for its buffers, and what the driver says the GPU holds;
// frame_passes, how many passes the last frame opened against how many one
// frame may; device_calls, the binds, parameter uploads and draws the last
// frame made through the device's table against the calls one more draw may
// add; device_pipelines, the distinct pipeline keys its draws used;
// pipeline_compiles, how many pipelines the driver had to compile in this
// run and how many an earlier one had compiled for it; pipeline_warmup, how
// many kinds of draw of the scene have theirs before they come into view;
// and decal_draws, the decals the last frame drew and the time their pass
// took.

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/core/engine_stats.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/render_device.h"

#include <cstdint>
#include <cstdio>

namespace engine::runtime {

namespace {

constexpr core::ConsoleCommandSpec kGpuTimesSpec{
    "gpu_times",
    "Report how long the GPU took over the last frames and, while "
    "r_gpu_times is on, over each pass in them",
    nullptr,
    0U,
    core::ConsoleValueType::Number,
    "The frames' average GPU time in milliseconds; 0 before one is measured "
    "or on a device with no GPU timers",
    false};

/// Why gpu_times lists no passes; null when it lists them.
const char *no_passes_reason(renderer::GpuTimesState state) noexcept {
  switch (state) {
  case renderer::GpuTimesState::Unsupported:
    return "passes: unsupported, this device times none";
  case renderer::GpuTimesState::Off:
    return "passes: not timed, set r_gpu_times true to time them";
  case renderer::GpuTimesState::Waiting:
    return "passes: no times yet, ask again in a few frames";
  case renderer::GpuTimesState::Measured:
    break;
  }
  return nullptr;
}

void print_gpu_time(const renderer::GpuPassTime &time) noexcept {
  char text[160] = {};
  std::snprintf(text, sizeof(text),
                "%s: %s, %.3f ms average, %.3f peak, %.3f last",
                time.label.view, time.label.pass,
                static_cast<double>(time.averageMs),
                static_cast<double>(time.peakMs),
                static_cast<double>(time.lastMs));
  core::console_print(text);
}

/// Only reads: a call can come many seconds after the one before, so the
/// timers it reports are switched by the cvar and not by asking.
void cmd_gpu_times(const char *const *, int, void *) noexcept {
  const renderer::RenderDevice *dev = renderer::render_device();
  const renderer::GpuTimes times = renderer::gpu_profiler_times();
  char text[128] = {};
  std::snprintf(text, sizeof(text), "%s, frames measured: %u",
                (dev != nullptr) ? dev->name : "no render device",
                times.frames);
  core::console_print(text);
  if (times.frames > 0U) {
    print_gpu_time(times.frame);
  }
  double outside = static_cast<double>(times.frame.averageMs);
  for (const renderer::GpuPassTime &time : times.passes) {
    print_gpu_time(time);
    outside -= static_cast<double>(time.averageMs);
  }
  const char *const reason = no_passes_reason(times.state);
  if (reason == nullptr) {
    std::snprintf(text, sizeof(text), "outside the passes, %.3f ms average",
                  outside);
  }
  core::console_print((reason != nullptr) ? reason : text);
  core::console_return_number(static_cast<double>(times.frame.averageMs));
}

constexpr core::ConsoleCommandSpec kGpuMemorySpec{
    "gpu_memory",
    "Report the render device's textures and buffers and their memory at "
    "the end of the last frame, and the memory the driver says is in use",
    nullptr,
    0U,
    core::ConsoleValueType::Integer,
    "Bytes the textures hold, by format and size; 0 before a frame or on a "
    "device that does not count them",
    false};

void cmd_gpu_memory(const char *const *, int, void *) noexcept {
  const renderer::RendererFrameStats stats =
      renderer::renderer_get_last_frame_stats();
  char text[128] = {};
  std::snprintf(text, sizeof(text), "%u textures, %.2f MB; %u buffers, %.2f MB",
                stats.gpuTextures,
                static_cast<double>(stats.gpuTextureBytes) / (1024.0 * 1024.0),
                stats.gpuBuffers,
                static_cast<double>(stats.gpuBufferBytes) / (1024.0 * 1024.0));
  core::console_print(text);
  if (stats.driverMemoryBudgetBytes == 0U) {
    core::console_print("driver: does not say");
  } else {
    std::snprintf(
        text, sizeof(text), "driver: %.2f MB in use of %.2f MB",
        static_cast<double>(stats.driverMemoryBytes) / (1024.0 * 1024.0),
        static_cast<double>(stats.driverMemoryBudgetBytes) / (1024.0 * 1024.0));
    core::console_print(text);
  }
  core::console_return_integer(
      static_cast<std::int64_t>(stats.gpuTextureBytes));
}

constexpr core::ConsoleCommandSpec kFramePassesSpec{
    "frame_passes",
    "Report the passes the render device's last frame opened, the most any "
    "frame has, and how many one frame may",
    nullptr,
    0U,
    core::ConsoleValueType::Integer,
    "Passes the last frame opened; 0 before a frame or on a device that "
    "does not count them",
    false};

void cmd_frame_passes(const char *const *, int, void *) noexcept {
  const renderer::RendererFrameStats stats =
      renderer::renderer_get_last_frame_stats();
  char text[128] = {};
  std::snprintf(text, sizeof(text), "%u passes, peak %u, budget %u",
                stats.framePasses, stats.peakFramePasses,
                stats.framePassBudget);
  core::console_print(text);
  core::console_return_integer(static_cast<std::int64_t>(stats.framePasses));
}

constexpr core::ConsoleCommandSpec kDeviceCallsSpec{
    "device_calls",
    "Report the binds, parameter uploads and draws the render device's last "
    "frame made, and the calls one more draw may add",
    nullptr,
    0U,
    core::ConsoleValueType::Integer,
    "The last frame's binds, uploads and draws together; 0 before a frame "
    "or on a device that does not count them",
    false};

void cmd_device_calls(const char *const *, int, void *) noexcept {
  const renderer::RendererFrameStats stats =
      renderer::renderer_get_last_frame_stats();
  char text[160] = {};
  std::snprintf(text, sizeof(text),
                "%u binds, %u uploads, %u draws; budget %u calls per draw",
                stats.deviceBinds, stats.deviceParamUploads, stats.deviceDraws,
                renderer::kDeviceCallsPerDrawBudget);
  core::console_print(text);
  core::console_return_integer(static_cast<std::int64_t>(stats.deviceBinds) +
                               stats.deviceParamUploads + stats.deviceDraws);
}

constexpr core::ConsoleCommandSpec kDevicePipelinesSpec{
    "device_pipelines",
    "Report the distinct pipeline states the render device's last frame "
    "drew with: program, vertex input, topology, render state and target "
    "formats",
    nullptr,
    0U,
    core::ConsoleValueType::Integer,
    "The last frame's distinct pipeline keys; 0 before a frame or on a "
    "device that does not count them",
    false};

void cmd_device_pipelines(const char *const *, int, void *) noexcept {
  const renderer::RendererFrameStats stats =
      renderer::renderer_get_last_frame_stats();
  char text[96] = {};
  std::snprintf(text, sizeof(text), "%u pipelines, at most %u counted",
                stats.devicePipelines, renderer::kMaxFramePipelineKeys);
  core::console_print(text);
  core::console_return_integer(
      static_cast<std::int64_t>(stats.devicePipelines));
}

constexpr core::ConsoleCommandSpec kPipelineCompilesSpec{
    "pipeline_compiles",
    "Report the pipelines the driver had to compile since the render device "
    "started, and those it was handed as an earlier run compiled them "
    "(r_pipeline_cache)",
    nullptr,
    0U,
    core::ConsoleValueType::Integer,
    "Pipelines compiled in this run; 0 before a frame or on a device that "
    "does not count them",
    false};

void cmd_pipeline_compiles(const char *const *, int, void *) noexcept {
  const renderer::RendererFrameStats stats =
      renderer::renderer_get_last_frame_stats();
  char text[96] = {};
  std::snprintf(text, sizeof(text), "%u compiled, %u reused",
                stats.pipelinesCompiled, stats.pipelinesReused);
  core::console_print(text);
  core::console_return_integer(
      static_cast<std::int64_t>(stats.pipelinesCompiled));
}

constexpr core::ConsoleCommandSpec kPipelineWarmupSpec{
    "pipeline_warmup",
    "Report the kinds of draw the scene holds that were drawn once off "
    "screen, so their pipelines are made, and those that still wait for it "
    "(r_pipeline_warmup)",
    nullptr,
    0U,
    core::ConsoleValueType::Boolean,
    "Whether that is done for everything the scene holds whose mesh is "
    "loaded; false while the warm-up is off or the device draws nothing",
    false};

void cmd_pipeline_warmup(const char *const *, int, void *) noexcept {
  const core::EngineStats stats = core::get_engine_stats();
  char text[96] = {};
  std::snprintf(text, sizeof(text), "%u kinds of draw ready, %u waiting",
                stats.drawKindsReady, stats.drawKindsWaiting);
  core::console_print(text);
  core::console_return_boolean(stats.drawKindsSettled);
}

constexpr core::ConsoleCommandSpec kDecalDrawsSpec{
    "decal_draws",
    "Report the decals the last frame drew and, while the passes are timed "
    "(r_gpu_times), the GPU time theirs took",
    nullptr,
    0U,
    core::ConsoleValueType::Integer,
    "The decals the last frame drew; 0 before a frame or on a forward frame",
    false};

void cmd_decal_draws(const char *const *, int, void *) noexcept {
  const renderer::RendererFrameStats stats =
      renderer::renderer_get_last_frame_stats();
  char text[96] = {};
  if (stats.gpuTimingAvailable) {
    std::snprintf(text, sizeof(text), "%u decals, %.3f ms", stats.decalDraws,
                  static_cast<double>(stats.gpuDecalMs));
  } else {
    std::snprintf(text, sizeof(text), "%u decals, time not measured",
                  stats.decalDraws);
  }
  core::console_print(text);
  core::console_return_integer(static_cast<std::int64_t>(stats.decalDraws));
}

} // namespace

void register_agent_render_commands() noexcept {
  static_cast<void>(
      core::console_register(kGpuTimesSpec, &cmd_gpu_times, nullptr));
  static_cast<void>(
      core::console_register(kGpuMemorySpec, &cmd_gpu_memory, nullptr));
  static_cast<void>(
      core::console_register(kFramePassesSpec, &cmd_frame_passes, nullptr));
  static_cast<void>(
      core::console_register(kDeviceCallsSpec, &cmd_device_calls, nullptr));
  static_cast<void>(core::console_register(kDevicePipelinesSpec,
                                           &cmd_device_pipelines, nullptr));
  static_cast<void>(core::console_register(kPipelineCompilesSpec,
                                           &cmd_pipeline_compiles, nullptr));
  static_cast<void>(core::console_register(kPipelineWarmupSpec,
                                           &cmd_pipeline_warmup, nullptr));
  static_cast<void>(
      core::console_register(kDecalDrawsSpec, &cmd_decal_draws, nullptr));
}

} // namespace engine::runtime

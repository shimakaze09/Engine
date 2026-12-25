// Implements the bgfx device's pass labels and GPU times. bgfx times a view
// only while its profiler flag is set, which on Vulkan also ends the render
// pass at every view change, so the timers stay off until time_passes. Its
// whole-frame timer always runs.

#include "render_device_bgfx_times.h"

#include "engine/core/logging.h"
#include "render_device_bgfx_context.h"

#include <array>
#include <cstdio>
#include <optional>

namespace engine::renderer::bgfx_backend {

namespace {

/// The one view id the device never opens: the editor's interface draws in
/// it, over the frame (editor/src/imgui_impl_bgfx.cpp).
constexpr std::uint16_t kInterfaceView = kMaxFrameViews;
constexpr GpuPassLabel kInterfaceLabel{"editor", "interface"};
static_assert(kTimedViews == std::size_t{kInterfaceView} + 1U,
              "every view id a frame may hold can be timed");

/// The number `label` is timed under; the frame's own, said once, when the
/// run has used more labels than the timeline holds.
std::uint8_t number_of(BgfxDeviceContext &ctx,
                       const GpuPassLabel &label) noexcept {
  const std::optional<std::uint8_t> number = ctx.gpuTimeline.number_of(label);
  if (!number.has_value() && !ctx.passLabelsFull) {
    ctx.passLabelsFull = true;
    char message[128] = {};
    std::snprintf(message, sizeof(message),
                  "more than %zu pass labels: '%s: %s' and later ones are "
                  "timed as the frame's own",
                  kMaxGpuPassLabels, label.view, label.pass);
    core::log_message(core::LogLevel::Warning, "render_device", message);
  }
  return number.value_or(0U);
}

GpuPassLabel bgfx_label_passes(const GpuPassLabel &label) noexcept {
  BgfxDeviceContext &ctx = device_context();
  const GpuPassLabel outer = ctx.passLabel;
  ctx.passLabel = {(label.view != nullptr) ? label.view : outer.view,
                   (label.pass != nullptr) ? label.pass : outer.pass};
  ctx.passLabelNumber = number_of(ctx, ctx.passLabel);
  return outer;
}

void bgfx_time_passes(bool on) noexcept {
  BgfxDeviceContext &ctx = device_context();
  if (on != ctx.gpuTimeline.times_passes()) {
    // The flag goes with the frame at its submit, so it holds for the views
    // this frame has already opened as well.
    bgfx::setDebug(on ? BGFX_DEBUG_PROFILER : BGFX_DEBUG_NONE);
    ctx.gpuTimeline.time_passes(on);
  }
}

GpuTimes bgfx_gpu_times() noexcept {
  return device_context().gpuTimeline.times();
}

} // namespace

void fill_bgfx_times_entries(RenderDevice *device) noexcept {
  device->label_passes = &bgfx_label_passes;
  device->time_passes = &bgfx_time_passes;
  device->gpu_times = &bgfx_gpu_times;
}

void label_view(std::uint16_t view) noexcept {
  BgfxDeviceContext &ctx = device_context();
  const std::uint8_t number = ctx.passLabelNumber;
  ctx.gpuTimeline.open_view(view, number);
  // A name stays with its view id from frame to frame, and most ids open for
  // the same pass in each, so bgfx is told only of the others.
  const auto name = static_cast<std::uint8_t>(number + 1U);
  if (ctx.viewNames[view] == name) {
    return;
  }
  ctx.viewNames[view] = name;
  const GpuPassLabel &label = ctx.gpuTimeline.label(number);
  char text[96] = {};
  std::snprintf(text, sizeof(text), "%s: %s", label.view, label.pass);
  bgfx::setViewName(view, text);
}

void record_gpu_times(std::uint32_t submitted) noexcept {
  BgfxDeviceContext &ctx = device_context();
  GpuPassTimeline &timeline = ctx.gpuTimeline;
  timeline.open_view(kInterfaceView, number_of(ctx, kInterfaceLabel));
  timeline.submit(submitted);
  // What bgfx hands back is of the frame before: the views it drew in, and
  // with each the newest time the GPU had then returned for that view id,
  // numbered by the frame it was taken in.
  const bgfx::Stats &stats = *bgfx::getStats();
  std::array<std::uint16_t, kTimedViews> drawn{};
  for (std::uint16_t i = 0U; i < stats.numViews; ++i) {
    drawn[i] = stats.viewStats[i].view;
  }
  timeline.expect(submitted - 1U, {drawn.data(), stats.numViews});
  for (std::uint16_t i = 0U; i < stats.numViews; ++i) {
    const bgfx::ViewStats &view = stats.viewStats[i];
    timeline.answer_view(view.gpuFrameNum, view.view,
                         {view.gpuTimeBegin, view.gpuTimeEnd});
  }
  timeline.answer_frame(stats.gpuFrameNum,
                        {stats.gpuTimeBegin, stats.gpuTimeEnd});
  timeline.measure(stats.gpuTimerFreq);
  ctx.passLabel = GpuPassLabel{};
  ctx.passLabelNumber = 0U;
}

void reset_gpu_times() noexcept {
  BgfxDeviceContext &ctx = device_context();
  ctx.gpuTimeline = GpuPassTimeline{};
  ctx.passLabel = GpuPassLabel{};
  ctx.passLabelNumber = 0U;
  ctx.passLabelsFull = false;
  ctx.viewNames.fill(0U);
}

} // namespace engine::renderer::bgfx_backend

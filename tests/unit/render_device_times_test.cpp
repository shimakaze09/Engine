// Verifies the bgfx device's pass labels and GPU times off the GPU, on the
// Noop renderer: every pass is opened under the label in force, which is the
// name bgfx is given for its view; a frame that opens other passes renames
// their views; a label lasts to the frame's end and no longer; running out of
// labels is said once and draws on; and a renderer with no timers and a driver
// that counts no memory report as much. What the timers measure is the pass
// times GPU test's.

#include "engine/core/logging.h"
#include "engine/renderer/render_device.h"
#include "gpu_pass_scope.h"
#include "render_device_bgfx_context.h"

#include "../test_harness.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace {

using namespace engine::renderer;
using engine::tests::TestContext;

/// What bgfx was last told view `view` is called; "" before it was told.
std::string view_name(std::uint16_t view) {
  const bgfx_backend::BgfxDeviceContext &ctx = bgfx_backend::device_context();
  if (ctx.viewNames[view] == 0U) {
    return "";
  }
  const GpuPassLabel &label = ctx.gpuTimeline.label(
      static_cast<std::uint8_t>(ctx.viewNames[view] - 1U));
  return std::string(label.view) + ": " + label.pass;
}

/// Opens a pass on the back buffer and returns the name of its view.
std::string open_pass(const RenderDevice *dev) {
  dev->bind_render_target(kBackBufferTarget);
  return view_name(bgfx_backend::device_context().currentView);
}

void check_views_are_named(TestContext &t, const RenderDevice *dev) {
  t.check(view_name(0U) == "frame: other", "the frame's own view is named");
  t.check(open_pass(dev) == "frame: other", "a pass without a label is other");
  {
    const GpuPassScope game(dev, {"game", "bloom"});
    t.check(open_pass(dev) == "game: bloom", "a pass is named by its label");
    const GpuPassScope tonemap(dev, {nullptr, "tonemap"});
    t.check(open_pass(dev) == "game: tonemap", "in the view it serves");
  }
  t.check(open_pass(dev) == "frame: other", "the scopes put it back");
  const std::uint16_t bloom = bgfx_backend::device_context().currentView - 2U;
  t.check(view_name(bloom) == "game: bloom", "each view keeps its own name");
  present_render_device();

  // The view ids are dealt out again: the id that was the bloom's is opened
  // for another pass.
  dev->label_passes({"scene", "sky"});
  for (std::uint16_t view = 1U; view <= bloom; ++view) {
    open_pass(dev);
  }
  t.check(view_name(bloom) == "scene: sky", "a view is renamed for its pass");
  present_render_device();
  t.check(open_pass(dev) == "frame: other", "a label ends with its frame");
  present_render_device();
}

void check_unmeasured(TestContext &t, const RenderDevice *dev) {
  t.check(dev->gpu_times().state == GpuTimesState::Off, "the timers start off");
  dev->time_passes(true);
  t.check(dev->gpu_times().state == GpuTimesState::Waiting,
          "once on, no answer yet is not a refusal");
  for (int frame = 0; frame < 40; ++frame) {
    open_pass(dev);
    present_render_device();
  }
  const GpuTimes times = dev->gpu_times();
  t.check((times.state == GpuTimesState::Unsupported) && times.passes.empty() &&
              (times.frames == 0U),
          "a renderer that never answers is unsupported, not a row of zeros");
  dev->time_passes(false);
  t.check(dev->gpu_times().state == GpuTimesState::Off, "and off again");

  const DeviceDebugStats stats = dev->debug_stats();
  t.check((stats.driverMemoryBytes == 0U) &&
              (stats.driverMemoryBudgetBytes == 0U),
          "a driver that counts no memory reads 0 of 0");
}

int g_fullLabels = 0;
void count_full_labels(engine::core::LogLevel level, const char *,
                       const char *message, void *) noexcept {
  const bool full =
      std::string(message).find("pass labels") != std::string::npos;
  if (full && (level == engine::core::LogLevel::Warning)) {
    ++g_fullLabels;
  }
}

void check_full_label_table(TestContext &t, const RenderDevice *dev) {
  static std::array<std::array<char, 16>, kMaxGpuPassLabels + 8U> names{};
  bool ran = true;
  for (std::size_t i = 0U; i < names.size(); ++i) {
    std::snprintf(names[i].data(), names[i].size(), "pass %zu", i);
    const GpuPassScope label(dev, {"game", names[i].data()});
    ran = ran && !open_pass(dev).empty();
  }
  t.check(ran, "every pass past the table still opens");
  t.check(view_name(bgfx_backend::device_context().currentView) ==
              "frame: other",
          "under the frame's own label");
  t.check(g_fullLabels == 1, "which is said once");
  present_render_device();
}

} // namespace

int main() {
  TestContext t{};
  if (!engine::core::initialize_logging() ||
      !engine::core::log_register_sink(&count_full_labels, nullptr)) {
    return 1;
  }
  t.check(initialize_render_device(), "initialize succeeds on Noop");
  const RenderDevice *dev = render_device();
  if (dev != nullptr) {
    check_views_are_named(t, dev);
    check_unmeasured(t, dev);
    check_full_label_table(t, dev);
  }
  shutdown_render_device();
  t.check(initialize_render_device() && (view_name(1U).empty()),
          "a device started again has named nothing yet");
  shutdown_render_device();
  engine::core::log_unregister_sink(&count_full_labels, nullptr);
  engine::core::shutdown_logging();
  return t.finish("render_device_times");
}

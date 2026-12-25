// Verifies the GPU profiler over a render device that times its own passes,
// as the bgfx device does: it has them timed only while r_gpu_times is set or
// a window keeps asking; a marked pass's time is that of the asked view's pass
// of its name in the newest frame, and 0 once a frame without it is measured;
// each mark labels what the device opens inside it and hands the label back;
// and the timings count as available only while there are measurements.

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/render_device.h"
#include "gpu_pass_scope.h"

#include "../fake_render_device.h"
#include "../test_harness.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

namespace {

using namespace engine::renderer;
using engine::tests::TestContext;

/// What the profiler told the fake device, and what the device answers.
struct TimingDevice final {
  bool timing = false;
  GpuPassLabel label{};
  GpuTimes times{};
};
TimingDevice g_device{};

GpuPassLabel fake_label_passes(const GpuPassLabel &label) noexcept {
  const GpuPassLabel outer = g_device.label;
  g_device.label = {(label.view != nullptr) ? label.view : outer.view,
                    (label.pass != nullptr) ? label.pass : outer.pass};
  return outer;
}
void fake_time_passes(bool on) noexcept { g_device.timing = on; }
GpuTimes fake_gpu_times() noexcept { return g_device.times; }

void install_timing_device() noexcept {
  engine::tests::reset_fake_device();
  RenderDevice &device = engine::tests::fake_device();
  device.label_passes = &fake_label_passes;
  device.time_passes = &fake_time_passes;
  device.gpu_times = &fake_gpu_times;
  g_device = TimingDevice{};
}

/// The label in force on the device, as its views are named.
std::string label_in_force() {
  return std::string(g_device.label.view) + ": " + g_device.label.pass;
}

int g_lines = 0;
void count_lines(engine::core::LogLevel, const char *, const char *,
                 void *) noexcept {
  ++g_lines;
}

void check_timed_only_on_demand(TestContext &t) {
  gpu_profiler_begin_frame();
  t.check(!g_device.timing, "nothing is timed until someone asks");

  t.check(engine::core::cvar_set_bool("r_gpu_times", true), "set the cvar");
  gpu_profiler_begin_frame();
  t.check(g_device.timing, "r_gpu_times has the passes timed");
  for (int frame = 0; frame < 100; ++frame) {
    gpu_profiler_begin_frame();
  }
  t.check(g_device.timing, "for as long as it is set");
  t.check(engine::core::cvar_set_bool("r_gpu_times", false), "clear it");
  gpu_profiler_begin_frame();
  t.check(!g_device.timing, "and no longer");
}

void check_requests_lapse(TestContext &t) {
  bool heldOn = true;
  for (int frame = 0; frame < 100; ++frame) {
    gpu_profiler_request_times();
    gpu_profiler_begin_frame();
    heldOn = heldOn && g_device.timing;
  }
  t.check(heldOn, "a window that asks each frame keeps the timers on");
  gpu_profiler_begin_frame();
  t.check(g_device.timing, "one frame without a request leaves them on");
  int left = 0;
  while (g_device.timing && (left < 1000)) {
    gpu_profiler_begin_frame();
    ++left;
  }
  t.check(!g_device.timing, "once nobody asks they go off");
}

void check_times_by_pass(TestContext &t) {
  // The Scene view's tonemap is another pass of the same name, and "sky" is
  // one no mark covers.
  const std::array<GpuPassTime, 4> measured{{
      {{"game", "g-buffer"}, 1.5F, 1.0F, 2.0F},
      {{"game", "sky"}, 9.0F, 9.0F, 9.0F},
      {{"game", "tonemap"}, 0.25F, 0.5F, 0.75F},
      {{"scene", "tonemap"}, 8.0F, 8.0F, 8.0F},
  }};
  gpu_profiler_begin_frame();
  t.check(!gpu_profiler_supported(), "nothing measured is not supported yet");
  t.check(gpu_profiler_pass_ms(GpuPassId::Tonemap) == 0.0F, "and reads 0");

  g_device.times = {GpuTimesState::Measured, 30U, {}, measured};
  gpu_profiler_begin_frame();
  t.check(gpu_profiler_supported(), "a measured frame is supported");
  t.check((gpu_profiler_pass_ms(GpuPassId::Tonemap) == 0.25F) &&
              (gpu_profiler_pass_ms(GpuPassId::GBuffer) == 1.5F),
          "a mark's time is its pass's in the Game view's newest frame");
  t.check((gpu_profiler_pass_ms(GpuPassId::Tonemap, RenderViewId::Scene) ==
           8.0F) &&
              (gpu_profiler_pass_ms(GpuPassId::GBuffer, RenderViewId::Scene) ==
               0.0F),
          "or, asked for the Scene view's, in that");
  t.check(gpu_profiler_pass_ms(GpuPassId::Bloom) == 0.0F,
          "a pass that did not run took 0");
  t.check(gpu_profiler_times().passes.data() == measured.data(),
          "gpu_profiler_times hands on every row");

  g_device.times.passes = {measured.data(), 1U};
  gpu_profiler_begin_frame();
  t.check(gpu_profiler_pass_ms(GpuPassId::Tonemap) == 0.0F,
          "a pass that stops running reads 0 again");
  g_device.times = {GpuTimesState::Waiting, 0U, {}, {}};
  gpu_profiler_begin_frame();
  t.check(!gpu_profiler_supported() &&
              (gpu_profiler_pass_ms(GpuPassId::GBuffer) == 0.0F),
          "with the measurements gone the timings are too");
}

void check_marks_label(TestContext &t) {
  const RenderDevice *dev = render_device();
  {
    const GpuPassScope view(dev, {"game", "setup"});
    t.check(label_in_force() == "game: setup", "a scope labels a view");
    {
      const GpuPassScope row(dev, {nullptr, "shadows"});
      gpu_profiler_begin_pass(GpuPassId::ShadowMap);
      t.check(label_in_force() == "game: cascade shadows",
              "a mark names its pass and keeps the view");
      gpu_profiler_end_pass(GpuPassId::ShadowMap);
      t.check(label_in_force() == "game: shadows", "its end names the row");
    }
    t.check(label_in_force() == "game: setup", "and the row's end the view");
  }
  t.check(label_in_force() == "frame: other", "nothing is left labeled");
}

void check_devices_without_timers(TestContext &t) {
  shutdown_gpu_profiler();
  engine::tests::reset_fake_device();
  t.check(initialize_gpu_profiler(), "a device that times nothing is no fault");
  gpu_profiler_request_times();
  gpu_profiler_begin_frame();
  t.check(!gpu_profiler_supported() &&
              (gpu_profiler_times().state == GpuTimesState::Unsupported),
          "and is reported as unsupported");
}

} // namespace

int main() {
  TestContext t{};
  if (!engine::core::initialize_logging() ||
      !engine::core::log_register_sink(&count_lines, nullptr)) {
    return 1;
  }
  install_timing_device();
  t.check(initialize_gpu_profiler(), "the profiler initializes");
  t.check(g_lines == 0, "a device that times its own passes is no news");
  check_timed_only_on_demand(t);
  check_requests_lapse(t);
  check_times_by_pass(t);
  check_marks_label(t);
  check_devices_without_timers(t);
  shutdown_gpu_profiler();
  engine::core::log_unregister_sink(&count_lines, nullptr);
  engine::core::shutdown_logging();
  return t.finish("gpu_profiler_passes");
}

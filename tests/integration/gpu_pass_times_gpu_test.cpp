// Verifies the GPU times of a frame's passes end to end, on the device that
// draws it (#1023): with r_gpu_times on, a few frames of a deferred scene with
// shadows, ambient occlusion, bloom, auto exposure and temporal AA, shown in
// the Game view and the editor's Scene view, give each of those passes a time
// in both views and leave none without a name; the frame stats' scene and
// tonemap times are measurements and not the zeros they used to be, of the
// Scene view too while the Game view is hidden; the gpu_times command returns
// the frame's and lists the passes'; and with the cvar off again nothing is
// timed. Vulkan and Direct3D must measure; a backend that cannot must say so
// itself, and is then named. The driver's own count of GPU memory reaches the
// frame stats too, on Vulkan for certain. How long anything took is printed
// and never judged.

#include "../gpu_scene_fixture.h"

#include "engine/core/console.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/gpu_profiler.h"

#include <array>
#include <cstdio>
#include <cstring>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::checked;
namespace core = engine::core;
namespace renderer = engine::renderer;

/// The passes this scene runs in each view, by their labels.
constexpr std::array<const char *, 9> kPasses{
    "cascade shadows", "g-buffer",    "ssao",  "deferred path", "sky",
    "velocity",        "temporal aa", "bloom", "tonemap"};

bool add_scene(World &world) noexcept {
  if (engine::tests::add_builtin_mesh(
          world, "builtin://plane",
          engine::tests::framed_floor_transform(20.0F),
          Vec3(0.8F, 0.8F, 0.8F)) == kInvalidEntity) {
    return false;
  }
  for (int i = 0; i < 4; ++i) {
    engine::runtime::Transform transform{};
    transform.position = Vec3(static_cast<float>(i * 2) - 3.0F, 1.0F, 0.0F);
    if (engine::tests::add_builtin_mesh(world, "builtin://cube", transform,
                                        Vec3(0.6F, 0.5F, 0.4F)) ==
        kInvalidEntity) {
      return false;
    }
  }
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = Vec3(0.4F, -1.0F, 0.3F);
  return (sun != kInvalidEntity) && world.add_light_component(sun, light) &&
         engine::tests::look_from(world, Vec3(0.0F, 4.0F, 8.0F),
                                  Vec3(0.0F, 0.5F, 0.0F));
}

bool scene_view(renderer::RenderViewDesc *outView) noexcept {
  outView->camera.position = Vec3(-6.0F, 5.0F, -6.0F);
  outView->camera.target = Vec3(0.0F, 0.5F, 0.0F);
  outView->width = 320;
  outView->height = 200;
  return true;
}

void print_row(const renderer::GpuPassTime &time) noexcept {
  std::printf(
      "  %-10s %-16s %8.3f ms average %8.3f peak %8.3f last\n", time.label.view,
      time.label.pass, static_cast<double>(time.averageMs),
      static_cast<double>(time.peakMs), static_cast<double>(time.lastMs));
}

/// Prints what was measured, and how the passes add up to the frame.
void print_times(const renderer::GpuTimes &times) noexcept {
  std::printf("GPU times on %s over %u frames\n",
              renderer::render_device()->name, times.frames);
  print_row(times.frame);
  double passes = 0.0;
  for (const renderer::GpuPassTime &time : times.passes) {
    print_row(time);
    passes += static_cast<double>(time.averageMs);
  }
  std::printf("the passes add up to %.3f ms of the frame's %.3f\n", passes,
              static_cast<double>(times.frame.averageMs));
}

bool has_row(const renderer::GpuTimes &times, const char *view,
             const char *pass) noexcept {
  for (const renderer::GpuPassTime &time : times.passes) {
    if ((std::strcmp(time.label.view, view) == 0) &&
        (std::strcmp(time.label.pass, pass) == 0)) {
      return true;
    }
  }
  std::fprintf(stderr, "FAIL: %s: %s has no time\n", view, pass);
  return false;
}

/// Every pass of the scene has a time in both views, and every time a name.
int check_rows(const renderer::GpuTimes &times) noexcept {
  bool all = true;
  for (const char *view : {"game", "scene"}) {
    for (const char *pass : kPasses) {
      all = has_row(times, view, pass) && all;
    }
  }
  for (const renderer::GpuPassTime &time : times.passes) {
    if (std::strcmp(time.label.view, "frame") == 0) {
      std::fprintf(stderr, "FAIL: a pass was drawn without a label\n");
      all = false;
    }
  }
  return all ? 0 : 21;
}

/// The stats the Profiler and an agent read of the last frame.
int check_stats() noexcept {
  const renderer::RendererFrameStats stats =
      renderer::renderer_get_last_frame_stats();
  if (!stats.gpuTimingAvailable || !(stats.gpuSceneMs > 0.0F) ||
      !(stats.gpuTonemapMs > 0.0F)) {
    std::fprintf(stderr, "FAIL: the frame stats hold no GPU time\n");
    return 22;
  }
  return 0;
}

/// The driver's count of GPU memory is in the stats. Vulkan's drivers have
/// one; what another backend says is printed.
int check_driver_memory(const char *device) noexcept {
  const renderer::RendererFrameStats stats =
      renderer::renderer_get_last_frame_stats();
  constexpr double kMegabyte = 1024.0 * 1024.0;
  std::printf("%s counts %.1f MB of GPU memory in use of %.1f MB\n", device,
              static_cast<double>(stats.driverMemoryBytes) / kMegabyte,
              static_cast<double>(stats.driverMemoryBudgetBytes) / kMegabyte);
  const bool counted =
      (stats.driverMemoryBytes > 0U) && (stats.driverMemoryBudgetBytes > 0U);
  if (!counted && (std::strstr(device, "Vulkan") != nullptr)) {
    std::fprintf(stderr, "FAIL: the driver's memory count is not in the "
                         "frame stats\n");
    return 28;
  }
  return 0;
}

/// With the Game view behind another panel the stats go on, and are the Scene
/// view's: the frame opens fewer passes, and those that are left are timed.
int check_scene_view_alone(engine::EnginePipeline &pipeline) noexcept {
  const std::uint32_t both =
      renderer::renderer_get_last_frame_stats().framePasses;
  engine::tests::detail::g_gameViewHidden = true;
  // Past the frames in flight, so the newest measured is one without it.
  const bool ran = engine::tests::settle_frames(pipeline, 12);
  engine::tests::detail::g_gameViewHidden = false;
  if (!ran) {
    return 26;
  }
  const std::uint32_t alone =
      renderer::renderer_get_last_frame_stats().framePasses;
  std::printf("%u passes with both views, %u with the Scene view alone\n",
              both, alone);
  if ((alone == 0U) || (alone >= both)) {
    std::fprintf(stderr, "FAIL: the stats stand still while the Game view is "
                         "hidden\n");
    return 27;
  }
  return check_stats();
}

/// gpu_times tells an agent the same: the frame's time, and a line a pass.
int check_command(const renderer::GpuTimes &times) noexcept {
  core::ConsoleResult result{};
  const std::size_t before = core::console_output_line_count();
  if (!core::console_execute("gpu_times", &result) || !result.ok ||
      !(result.number > 0.0) ||
      (result.number != static_cast<double>(times.frame.averageMs))) {
    std::fprintf(stderr, "FAIL: gpu_times does not return the frame's time\n");
    return 24;
  }
  bool listed = false;
  char line[256] = {};
  for (std::size_t i = before; i < core::console_output_line_count(); ++i) {
    listed = listed || (core::console_get_output_line(i, line, sizeof(line)) &&
                        (std::strstr(line, "game: tonemap, ") != nullptr));
  }
  if (!listed) {
    std::fprintf(stderr, "FAIL: gpu_times does not list the tonemap\n");
    return 25;
  }
  return 0;
}

/// Whether bgfx has timers for its views on `name`: all of Direct3D and
/// Vulkan. Metal's time whole frames only, and OpenGL's depend on the driver.
bool must_measure(const char *name) noexcept {
  return (std::strstr(name, "Vulkan") != nullptr) ||
         (std::strstr(name, "Direct3D") != nullptr);
}

/// Runs frames until the passes are measured or known not to be, at most
/// `limit` of them.
bool run_until_answered(engine::EnginePipeline &pipeline, int limit) noexcept {
  for (int frame = 0; frame < limit; ++frame) {
    if (!pipeline.execute_frame()) {
      return false;
    }
    const renderer::GpuTimesState state = renderer::gpu_profiler_times().state;
    if ((state == renderer::GpuTimesState::Measured) ||
        (state == renderer::GpuTimesState::Unsupported)) {
      break;
    }
  }
  // The frame stats hold what the frame before last had, so a few more.
  return engine::tests::settle_frames(pipeline);
}

int check_measured(engine::EnginePipeline &pipeline) noexcept {
  if (!run_until_answered(pipeline, 60)) {
    return 12;
  }
  const char *const device = renderer::render_device()->name;
  int result = check_driver_memory(device);
  const renderer::GpuTimes times = renderer::gpu_profiler_times();
  if (times.state == renderer::GpuTimesState::Measured) {
    print_times(times);
    result = (result != 0) ? result : check_rows(times);
    result = (result != 0) ? result : check_stats();
    result = (result != 0) ? result : check_command(times);
    return (result != 0) ? result : check_scene_view_alone(pipeline);
  }
  if ((times.state != renderer::GpuTimesState::Unsupported) ||
      must_measure(device)) {
    std::fprintf(stderr, "FAIL: %s timed no pass\n", device);
    return 20;
  }
  std::printf("%s times no passes and says so\n", device);
  return result;
}

int run(engine::EnginePipeline &pipeline, World &world) noexcept {
  for (const char *effect : {"r_ssao", "r_bloom", "r_taa"}) {
    checked(core::cvar_set_bool(effect, true), effect);
  }
  if (!add_scene(world)) {
    return 10;
  }
  if (!engine::tests::settle_frames(pipeline) ||
      renderer::renderer_get_last_frame_stats().gpuTimingAvailable ||
      (renderer::gpu_profiler_times().state != renderer::GpuTimesState::Off)) {
    std::fprintf(stderr, "FAIL: passes were timed with nobody asking\n");
    return 11;
  }
  checked(core::cvar_set_bool("r_gpu_times", true), "r_gpu_times");
  engine::tests::detail::g_sceneView = &scene_view;
  int result = check_measured(pipeline);
  engine::tests::detail::g_sceneView = nullptr;

  checked(core::cvar_set_bool("r_gpu_times", false), "r_gpu_times");
  if ((result == 0) &&
      (!engine::tests::settle_frames(pipeline, 2) ||
       renderer::renderer_get_last_frame_stats().gpuTimingAvailable)) {
    std::fprintf(stderr, "FAIL: the timers did not go off\n");
    result = 23;
  }
  return result;
}

} // namespace

/// Runs this executable or test program.
int main() {
  return engine::tests::run_gpu_scene_test("gpu_pass_times_gpu_test", &run);
}

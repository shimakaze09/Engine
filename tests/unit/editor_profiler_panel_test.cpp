// Verifies the editor's stats surfaces start out of the way and each
// appears on its own toggle: as registered, the overlay's r_showStats and
// the Profiler window's editor.show_profiler are off, a closed Profiler
// draws nothing, and setting its cvar draws the window. An open Profiler
// names every memory subsystem in full (a fixed-width column used to cut
// them off) and says "not measured" for GPU timings the device cannot
// take instead of printing zeros, and lists no row for an allocator
// nothing allocates from. Its CPU section has as many lanes for each thread
// whether it did something in the frame or not, with the scopes' bars inside
// the window, says when a frame has more scopes than it draws, and lists each
// scope's average under the scope it runs in. Its
// GPU section lists each pass measured under its view, or says why there is
// none, and an open Profiler has the render device time its passes. The log
// centre draws as the Log panel.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>

#include "../test_harness.h"
#include "editor_panel_windows.h"
#include "editor_panels_console.h"
#include "editor_panels_diagnostics.h"
#include "engine/core/cvar.h"
#include "engine/core/engine_stats.h"
#include "engine/core/job_system.h"
#include "engine/core/mem_tracker.h"
#include "engine/core/profiler.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/render_device.h"

namespace {

engine::tests::TestContext g_tests;

/// Draws one frame of the Profiler window from `stats`; true when the
/// window was submitted this frame. `text`, when given, receives what the
/// frame rendered as text.
bool profiler_frame(const engine::core::EngineStats &stats,
                    std::string *text = nullptr) noexcept {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(640.0F, 700.0F));
  engine::editor::draw_profiler_panel(stats);
  if (text != nullptr) {
    *text = GImGui->LogBuffer.c_str();
  }
  ImGui::LogFinish();
  ImGui::Render();
  const ImGuiWindow *window = ImGui::FindWindowByName("Profiler");
  return (window != nullptr) && window->Active;
}

/// The text `draw` draws for `times`, in a window of its own.
template <typename Times>
std::string section_text(void (*draw)(const Times &) noexcept,
                         const Times &times) {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  ImGui::SetNextWindowSize(ImVec2(640.0F, 400.0F));
  ImGui::Begin("Section");
  draw(times);
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::End();
  ImGui::Render();
  return text;
}

bool shows(const std::string &text, const char *part) {
  return text.find(part) != std::string::npos;
}

void check_cpu_averages() {
  using namespace engine::core;
  const std::array<CpuScopeTime, 3> scopes{{
      {"simulate", 0U, false, 1.0F, 2.0F, 3.0F, 3.0F},
      {"callbacks", 1U, false, 2.0F, 0.5F, 1.5F, 0.75F},
      {"physics-chunk", 0U, true, 8.0F, 12.0F, 15.0F, 1.0F},
  }};
  CpuTimes times{};
  times.frames = 30U;
  times.averageMs = 8.0F;
  times.scopes = scopes;
  const std::string text = section_text(&engine::editor::draw_cpu_times, times);
  g_tests.check(shows(text, "30 frames of 8.000 ms"),
                "the CPU averages say what they are of");
  g_tests.check(shows(text, "simulate") && shows(text, "2.000 ms") &&
                    shows(text, "  callbacks") && shows(text, "0.500 ms"),
                "a scope's average is listed under the scope it runs in");
  g_tests.check(shows(text, "physics-chunk (job)") && shows(text, "12.000 ms"),
                "a job's is listed as a job, over all the threads it ran on");
  g_tests.check(!shows(text, "left out"), "and nothing is said to be missing");
  times.dropped = 7U;
  g_tests.check(shows(section_text(&engine::editor::draw_cpu_times, times),
                      "7 scopes had no room"),
                "unless something is");
}

std::atomic<std::uint32_t> g_met{0U};

/// Holds its thread until a second one runs it too.
void meet(void * /*data*/) noexcept {
  g_met.fetch_add(1U, std::memory_order_acq_rel);
  while (g_met.load(std::memory_order_acquire) < 2U) {
    std::this_thread::yield();
  }
}

/// Opens more scopes than a thread's track holds, once three threads do.
void fill_a_track(void * /*data*/) noexcept {
  g_met.fetch_add(1U, std::memory_order_acq_rel);
  while (g_met.load(std::memory_order_acquire) < 3U) {
    std::this_thread::yield();
  }
  for (std::uint32_t i = 0U; i < 600U; ++i) {
    PROFILE_SCOPE("step");
  }
}

/// Whether the frame just rendered has bars in the threads' lanes and all of
/// them lie within a window `width` wide at the left of the screen.
bool bars_are_inside(float width) {
  // Nothing else the panel draws has a bar's green and alpha.
  constexpr ImU32 kChannels = IM_COL32(0, 255, 0, 255);
  constexpr ImU32 kBar = IM_COL32(0, 180, 0, 220);
  bool any = false;
  bool inside = true;
  for (const ImDrawList *const list : ImGui::GetDrawData()->CmdLists) {
    for (const ImDrawVert &corner : list->VtxBuffer) {
      if ((corner.col & kChannels) == kBar) {
        any = true;
        inside = inside && (corner.pos.x >= 0.0F) && (corner.pos.x <= width);
      }
    }
  }
  return any && inside;
}

/// How tall the open Profiler's contents are.
float profiler_height(const engine::core::EngineStats &stats) {
  // A window measures what the frame before put in it.
  static_cast<void>(profiler_frame(stats));
  static_cast<void>(profiler_frame(stats));
  const ImGuiWindow *const window = ImGui::FindWindowByName("Profiler");
  return (window != nullptr) ? window->ContentSize.y : 0.0F;
}

/// A frame whose two jobs ran on the main thread and the only worker has the
/// lanes of both beside their names, and of no other thread.
void check_cpu_threads(const char *profilerCvar) {
  using namespace engine::core;
  g_tests.check(initialize_profiler() && initialize_job_system(1U),
                "start the profiler and a worker");
  profiler_begin_frame();
  {
    PROFILE_SCOPE("whole frame");
    g_tests.check(begin_frame_graph(), "open a graph");
    static_cast<void>(submit({&meet, nullptr, "first"}));
    static_cast<void>(submit({&meet, nullptr, "second"}));
    wait_all();
    g_tests.check(end_frame_graph().succeeded(), "the jobs ran");
  }
  profiler_end_frame();

  // The pipeline draws the panel inside the next frame.
  profiler_begin_frame();
  static_cast<void>(cvar_set_bool(profilerCvar, true));
  const EngineStats stats{};
  std::string text;
  static_cast<void>(profiler_frame(stats, &text));
  g_tests.check(shows(text, "Main thread") && shows(text, "Worker 1") &&
                    !shows(text, "Worker 2"),
                "each thread has its lanes, by name");
  g_tests.check(bars_are_inside(640.0F),
                "with the scopes' bars across the window and not beyond it");
  g_tests.check(!shows(text, "scopes are drawn"), "and none left out");
  g_tests.check(shows(text, "first (job)") && shows(text, "second (job)"),
                "and both jobs are in the averages");
  const float busy = profiler_height(stats);
  { PROFILE_SCOPE("whole frame"); }
  profiler_end_frame();
  profiler_begin_frame();
  static_cast<void>(profiler_frame(stats, &text));
  g_tests.check(shows(text, "Worker 1") && (profiler_height(stats) == busy),
                "a worker with nothing to do keeps its lanes, so what is below "
                "them stands still");
  static_cast<void>(cvar_set_bool(profilerCvar, false));
  profiler_end_frame();
  shutdown_job_system();
  shutdown_profiler();
}

/// A frame of more scopes than the lanes draw says so.
void check_busy_frame(const char *profilerCvar) {
  using namespace engine::core;
  g_tests.check(initialize_profiler() && initialize_job_system(2U),
                "start the profiler and two workers");
  g_met.store(0U, std::memory_order_release);
  profiler_begin_frame();
  g_tests.check(begin_frame_graph(), "open a graph");
  for (const char *const name : {"one", "two", "three"}) {
    static_cast<void>(submit({&fill_a_track, nullptr, name}));
  }
  wait_all();
  g_tests.check(end_frame_graph().succeeded(), "the jobs ran");
  profiler_end_frame();

  profiler_begin_frame();
  static_cast<void>(cvar_set_bool(profilerCvar, true));
  std::string text;
  static_cast<void>(profiler_frame(EngineStats{}, &text));
  g_tests.check(shows(text, "Only the frame's first 1024 scopes are drawn"),
                "a frame of more scopes than are drawn says so");
  static_cast<void>(cvar_set_bool(profilerCvar, false));
  profiler_end_frame();
  shutdown_job_system();
  shutdown_profiler();
}

void check_gpu_section() {
  using namespace engine::renderer;
  const auto gpu_section_text = [](const GpuTimes &shown) {
    return section_text(&engine::editor::draw_gpu_times, shown);
  };
  const std::array<GpuPassTime, 2> passes{{
      {{"game", "bloom"}, 0.5F, 0.25F, 0.75F},
      {{"scene", "tonemap"}, 2.0F, 1.0F, 3.0F},
  }};
  GpuTimes times{};
  times.state = GpuTimesState::Measured;
  times.frames = 30U;
  times.frame = {{"frame", "whole"}, 4.0F, 2.0F, 5.0F};
  times.passes = passes;
  const std::string measured = gpu_section_text(times);
  g_tests.check(shows(measured, "Whole frame") && shows(measured, "2.000 ms"),
                "the GPU section starts with the frame");
  g_tests.check(shows(measured, "game: bloom") && shows(measured, "0.250 ms") &&
                    shows(measured, "scene: tonemap") &&
                    shows(measured, "1.000 ms"),
                "then each pass under its view, with its average");
  g_tests.check(shows(gpu_section_text({}), "times no passes"),
                "a device with no timers is said to have none");
  times = GpuTimes{};
  times.state = GpuTimesState::Waiting;
  g_tests.check(shows(gpu_section_text(times), "Waiting"),
                "and one that has yet to answer is waited for");
}

/// Draws the open Profiler over the headless device: by the renderer's next
/// frame the device times its passes, and stops some time after it closes.
void check_open_profiler_asks_for_times(const char *profilerCvar) {
  using namespace engine::renderer;
  const engine::core::EngineStats stats{};
  g_tests.check(initialize_render_device() && initialize_gpu_profiler(),
                "start the headless device");
  gpu_profiler_begin_frame();
  g_tests.check(gpu_profiler_times().state == GpuTimesState::Off,
                "nothing is timed while the Profiler is closed");
  static_cast<void>(engine::core::cvar_set_bool(profilerCvar, true));
  static_cast<void>(profiler_frame(stats));
  gpu_profiler_begin_frame();
  g_tests.check(gpu_profiler_times().state != GpuTimesState::Off,
                "an open Profiler has the passes timed");
  static_cast<void>(engine::core::cvar_set_bool(profilerCvar, false));
  for (int frame = 0; frame < 120; ++frame) {
    static_cast<void>(profiler_frame(stats));
    gpu_profiler_begin_frame();
  }
  g_tests.check(gpu_profiler_times().state == GpuTimesState::Off,
                "and a closed one lets them go");
  shutdown_gpu_profiler();
  shutdown_render_device();
}

} // namespace

int main() {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1280.0F, 720.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

  engine::editor::register_stats_cvars();
  engine::editor::register_panel_cvars();
  const char *const profilerCvar =
      engine::editor::panel_window(engine::editor::EditorPanel::Profiler).cvar;
  g_tests.check(
      !engine::core::cvar_get_bool(engine::editor::kShowStatsCvar, true),
      "the stats overlay is off by default");
  g_tests.check(!engine::core::cvar_get_bool(profilerCvar, true),
                "the Profiler window is closed by default");
  const engine::core::EngineStats stats{};
  g_tests.check(!profiler_frame(stats), "a closed Profiler draws nothing");

  g_tests.check(engine::core::cvar_set_bool(profilerCvar, true),
                "open the Profiler");
  g_tests.check(profiler_frame(stats), "an open Profiler draws its window");

  std::string text;
  static_cast<void>(profiler_frame(stats, &text));
  std::array<engine::core::MemTagSnapshot, engine::core::kMemTagCount> snaps =
      std::array<engine::core::MemTagSnapshot, engine::core::kMemTagCount>();
  const std::size_t tagCount =
      engine::core::mem_tracker_snapshot(snaps.data(), snaps.size());
  bool everyName = tagCount > 0U;
  for (std::size_t i = 0U; i < tagCount; ++i) {
    everyName =
        everyName && (text.find(engine::core::mem_tag_name(snaps[i].tag)) !=
                      std::string::npos);
  }
  g_tests.check(everyName, "every memory subsystem is named");
  // The names' column is as wide as the widest name, so no bar starts
  // over one.
  float widestName = 0.0F;
  for (std::size_t i = 0U; i < tagCount; ++i) {
    const float tagWidth =
        ImGui::CalcTextSize(engine::core::mem_tag_name(snaps[i].tag)).x;
    widestName = (tagWidth > widestName) ? tagWidth : widestName;
  }
  const ImGuiWindow *profiler = ImGui::FindWindowByName("Profiler");
  const ImGuiTable *memory =
      (profiler != nullptr)
          ? ImGui::TableFindByID(ImHashStr("##memory", 0, profiler->ID))
          : nullptr;
  g_tests.check((memory != nullptr) &&
                    (memory->Columns[0].WidthGiven >= widestName),
                "the memory names' column fits the widest name");
  g_tests.check((text.find("Frame time") != std::string::npos) &&
                    (text.find("Draw calls") != std::string::npos) &&
                    (text.find("Job utilization (%)") != std::string::npos),
                "the Profiler graphs frame time, draw calls and jobs");
  g_tests.check(text.find("GPU scene") != std::string::npos,
                "the GPU rows are listed");
  g_tests.check(text.find("not measured") != std::string::npos,
                "unmeasurable GPU timings read \"not measured\"");
  // Nothing allocates from a frame arena, so no row reports one: a
  // constant "0.0 KB in 0 allocations" read as a measured zero.
  g_tests.check(text.find("Frame allocator") == std::string::npos,
                "the Profiler lists no frame-allocator row");

  engine::core::EngineStats measured{};
  measured.gpuTimingAvailable = true;
  measured.gpuSceneMs = 1.25F;
  static_cast<void>(profiler_frame(measured, &text));
  g_tests.check(text.find("1.250 ms") != std::string::npos,
                "a measured GPU timing is printed");

  static_cast<void>(engine::core::cvar_set_bool(profilerCvar, false));
  g_tests.check(!profiler_frame(stats), "closing it again hides it");

  check_cpu_averages();
  check_cpu_threads(profilerCvar);
  check_busy_frame(profilerCvar);
  check_gpu_section();
  check_open_profiler_asks_for_times(profilerCvar);

  // The log centre is the Log panel, named as Unreal's Output Log is,
  // never after the operating-system console.
  ImGui::NewFrame();
  engine::editor::draw_console_panel();
  ImGui::Render();
  const ImGuiWindow *log = ImGui::FindWindowByName("Log");
  g_tests.check((log != nullptr) && log->Active,
                "the log centre draws as the Log panel");
  g_tests.check(ImGui::FindWindowByName("Console") == nullptr,
                "no panel is named Console");

  ImGui::DestroyContext();
  return g_tests.finish("editor_profiler_panel");
}

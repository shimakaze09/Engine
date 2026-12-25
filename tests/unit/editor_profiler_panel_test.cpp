// Verifies the editor's stats surfaces start out of the way and each
// appears on its own toggle: as registered, the overlay's r_showStats and
// the Profiler window's editor.show_profiler are off, a closed Profiler
// draws nothing, and setting its cvar draws the window. An open Profiler
// names every memory subsystem in full (a fixed-width column used to cut
// them off) and says "not measured" for GPU timings the device cannot
// take instead of printing zeros, and lists no row for an allocator
// nothing allocates from. Its GPU section lists each pass measured under its
// view, or says why there is none, and an open Profiler has the render device
// time its passes. The log centre draws as the Log panel.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <array>
#include <cstddef>
#include <string>

#include "../test_harness.h"
#include "editor_panel_windows.h"
#include "editor_panels_console.h"
#include "editor_panels_diagnostics.h"
#include "engine/core/cvar.h"
#include "engine/core/engine_stats.h"
#include "engine/core/mem_tracker.h"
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

/// The text the GPU section draws for `times`, in a window of its own.
std::string gpu_section_text(const engine::renderer::GpuTimes &times) {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  ImGui::SetNextWindowSize(ImVec2(640.0F, 400.0F));
  ImGui::Begin("GPU section");
  engine::editor::draw_gpu_times(times);
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::End();
  ImGui::Render();
  return text;
}

void check_gpu_section() {
  using namespace engine::renderer;
  const auto shows = [](const std::string &text, const char *part) {
    return text.find(part) != std::string::npos;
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

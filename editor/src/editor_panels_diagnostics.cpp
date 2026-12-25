// Implements the editor's Profiler window (frame numbers, CPU flame graph by
// thread, CPU time by stage and job, GPU time by pass, memory by subsystem)
// and the stats overlay over the Game or Scene view.

#include "editor_panels_diagnostics.h"

#include "editor_commands.h"
#include "editor_facet_controls.h"
#include "editor_facet_tooltip.h"
#include "editor_frame_history.h"
#include "editor_panel_windows.h"
#include "editor_session.h"
#include "editor_symbols.h"

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <span>
#include <vector>

#include "engine/core/cvar.h"
#include "engine/core/engine_stats.h"
#include "engine/core/job_system.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/mem_tracker.h"
#include "engine/core/profiler.h"
#include "engine/core/reflect.h"
#include "engine/editor/editor_camera.h"
#include "engine/engine.h"
#include "engine/math/transform.h"
#include "engine/math/vec2.h"
#include "engine/math/vec4.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include "ImGuizmo.h"

#include "engine/editor/command_history.h"

namespace engine::editor {

namespace {

/// Where one thread's scopes are drawn: the corner of its first lane, how
/// long a millisecond is, and how tall a bar and the lane it is in are.
struct FlameLanes final {
  ImVec2 origin{};
  float pixelsPerMs = 0.0F;
  float barHeight = 0.0F;
  float laneHeight = 0.0F;
};

/// Draws the `index`th scope of a thread as a bar in the lane of its depth,
/// with its name and time on it where they fit, and on hover where not.
void draw_flame_bar(const FlameLanes &lanes, const core::ProfileEntry &entry,
                    float startMs, std::size_t index) noexcept {
  const float x0 = lanes.origin.x + (startMs * lanes.pixelsPerMs);
  const float x1 = x0 + (entry.durationMs * lanes.pixelsPerMs);
  const float y0 =
      lanes.origin.y + (static_cast<float>(entry.depth) * lanes.laneHeight);
  const float y1 = y0 + lanes.barHeight;
  const int colorSeed =
      static_cast<int>((index * 37U + entry.depth * 19U) % 155U);
  const ImU32 color = IM_COL32(80 + colorSeed, 180, 240 - (colorSeed / 2), 220);
  ImDrawList *drawList = ImGui::GetWindowDrawList();
  drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), color,
                          editor_px(2.0F));

  char label[96] = {};
  std::snprintf(label, sizeof(label), "%s %.2fms",
                (entry.name != nullptr) ? entry.name : "<unnamed>",
                static_cast<double>(entry.durationMs));
  // A bar of less than a pixel can still be pointed at.
  if (ImGui::IsWindowHovered() &&
      ImGui::IsMouseHoveringRect(ImVec2(x0, y0),
                                 ImVec2(std::max(x1, x0 + 1.0F), y1))) {
    show_tooltip("%s", label);
  }
  // Narrower than this, a bar shows no label rather than a clipped stub.
  if ((x1 - x0) < ImGui::CalcTextSize("MMM").x) {
    return;
  }
  // Clipped to its own bar, so a label never runs over its neighbours.
  drawList->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);
  drawList->AddText(ImVec2(x0 + editor_px(3.0F),
                           y0 + (ImGui::GetStyle().FramePadding.y * 0.5F)),
                    IM_COL32(0, 0, 0, 255), label);
  drawList->PopClipRect();
}

/// Draws the scopes of thread `track` beside its name, a lane for each depth
/// they nest to, with `frameMs` across the rest of the window. `startMs` has
/// where each begins.
void draw_flame_track(std::uint32_t track,
                      std::span<const core::ProfileEntry> entries,
                      const float *startMs, float frameMs) noexcept {
  // As deep as a frame's scopes and a job's go. A thread has as many lanes
  // when it did less, so what is below them does not jump from frame to frame.
  constexpr std::uint32_t kMainLanes = 4U;
  constexpr std::uint32_t kWorkerLanes = 2U;
  constexpr const char *kMainName = "Main thread";
  const ImVec2 corner = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const float nameWidth =
      ImGui::CalcTextSize(kMainName).x + ImGui::GetStyle().ItemSpacing.x;
  std::uint32_t laneCount = (track == 0U) ? kMainLanes : kWorkerLanes;
  for (const core::ProfileEntry &entry : entries) {
    laneCount = std::max(laneCount, entry.depth + 1U);
  }
  FlameLanes lanes{};
  lanes.origin = ImVec2(corner.x + nameWidth, corner.y);
  lanes.pixelsPerMs = std::max(width - nameWidth, 1.0F) / frameMs;
  // A bar is one line of text tall, so its label fits inside it.
  lanes.barHeight = ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.y;
  lanes.laneHeight = lanes.barHeight + editor_px(2.0F);
  const float height = static_cast<float>(laneCount) * lanes.laneHeight;

  if (track == 0U) {
    ImGui::TextUnformatted(kMainName);
  } else {
    ImGui::Text("Worker %u", track);
  }
  ImGui::GetWindowDrawList()->AddRectFilled(
      lanes.origin,
      ImVec2(corner.x + width, corner.y + height - editor_px(2.0F)),
      ImGui::GetColorU32(ImGuiCol_FrameBg), editor_px(2.0F));
  for (std::size_t i = 0U; i < entries.size(); ++i) {
    draw_flame_bar(lanes, entries[i], startMs[i], i);
  }
  ImGui::SetCursorScreenPos(corner);
  ImGui::Dummy(ImVec2(width, height));
}

/// Draws the last frame's CPU scopes against one time line, thread by thread,
/// those with nothing to do included, and says so when it has too many.
void draw_profiler_flame_graph() noexcept {
  // Reads one more than it draws, to know whether that is all of them.
  std::array<core::ProfileEntry, core::kMaxFlameEntries + 1U> entries =
      std::array<core::ProfileEntry, core::kMaxFlameEntries + 1U>();
  const std::size_t found =
      core::profiler_get_entries(entries.data(), entries.size());
  if (found == 0U) {
    ImGui::TextUnformatted("Profiler: no samples");
    return;
  }
  const std::size_t count = std::min(found, core::kMaxFlameEntries);
  std::array<float, core::kMaxFlameEntries> startMs{};
  static_cast<void>(core::profiler_compute_flame_starts(
      entries.data(), count, startMs.data(), nullptr));
  const float frameMs = std::max(core::profiler_frame_time_ms(), 0.001F);
  const std::uint32_t threads =
      std::max(core::thread_count(), entries[count - 1U].track + 1U);
  std::size_t first = 0U;
  for (std::uint32_t track = 0U; track < threads; ++track) {
    std::size_t end = first;
    while ((end < count) && (entries[end].track == track)) {
      ++end;
    }
    draw_flame_track(track, {entries.data() + first, end - first},
                     startMs.data() + first, frameMs);
    first = end;
  }
  if (found > count) {
    ImGui::TextDisabled("Only the frame's first %u scopes are drawn",
                        static_cast<std::uint32_t>(count));
  }
}

/// Reads one kept frame's value of a series for ImGui::PlotLines.
float plot_value(void *data, int index) noexcept {
  const FrameSeries series = *static_cast<const FrameSeries *>(data);
  return frame_history_value(series, static_cast<std::size_t>(index));
}

/// How a graph writes its values: with `digits` decimals, 0 for a count,
/// and `suffix` after the latest; and what its name says on hover, "" for
/// nothing.
struct SeriesUnit final {
  const char *suffix = "";
  int digits = 2;
  const char *help = "";
};

/// What the frame time counts: the pipeline stops its clock once the frame is
/// ready to be drawn.
constexpr const char *kFrameTimeHelp =
    "The work from reading input to having the frame ready to draw. Drawing it "
    "and waiting for the display come after, and are not counted.";
constexpr const char *kGpuTimeHelp =
    "From the GPU's first command of a frame to its last, on average over the "
    "last half second. The GPU section below shows where it goes.";

/// The line over a graph: what it shows at the left and its latest, average
/// and highest values at the right, or under the name where the two do not
/// fit beside each other. They stay out of the plot, where a flat line
/// would be drawn straight through them.
void draw_series_heading(const char *label, const FrameSeriesSummary &summary,
                         const SeriesUnit &unit) noexcept {
  char values[96] = {};
  std::snprintf(values, sizeof(values), "%.*f%s  avg %.*f  max %.*f",
                unit.digits, static_cast<double>(summary.current), unit.suffix,
                unit.digits, static_cast<double>(summary.average), unit.digits,
                static_cast<double>(summary.maximum));
  const float left = ImGui::GetCursorPosX();
  const float room = ImGui::GetContentRegionAvail().x;
  const float gap = ImGui::GetStyle().ItemSpacing.x;
  const float valuesWidth = ImGui::CalcTextSize(values).x;
  ImGui::TextUnformatted(label);
  const float labelWidth = ImGui::GetItemRectSize().x;
  if (unit.help[0] != '\0') {
    show_item_tooltip("%s", unit.help);
  }
  if ((labelWidth + gap + valuesWidth) <= room) {
    ImGui::SameLine();
    ImGui::SetCursorPosX(left + room - valuesWidth);
  }
  ImGui::PushStyleColor(ImGuiCol_Text, theme_tone_color(ThemeTone::Secondary));
  ImGui::TextUnformatted(values);
  ImGui::PopStyleColor();
}

/// The lines a frame has to stay under to be shown 60 or 30 times a second,
/// over the plot last drawn, whose top stands for `scaleMax` milliseconds.
/// Each is named under its line wherever the next one leaves the room.
void draw_frame_budgets(float scaleMax) noexcept {
  struct Budget final {
    float ms;
    const char *name;
    ThemeTone tone;
  };
  constexpr Budget kBudgets[] = {
      {1000.0F / 60.0F, "60 fps", ThemeTone::Success},
      {1000.0F / 30.0F, "30 fps", ThemeTone::Warning}};
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  const float textSize = ImGui::GetFontSize() * 0.8F;
  const float inset = editor_px(4.0F);
  ImDrawList *list = ImGui::GetWindowDrawList();
  float floor = max.y;
  for (const Budget &budget : kBudgets) {
    const ImU32 ink = ImGui::GetColorU32(theme_tone_color(budget.tone));
    const float y = max.y - ((budget.ms / scaleMax) * (max.y - min.y));
    list->AddLine(ImVec2(min.x, y), ImVec2(max.x, y), ink);
    if ((floor - y) >= (textSize + inset)) {
      list->AddText(ImGui::GetFont(), textSize, ImVec2(min.x + inset, y), ink,
                    budget.name);
    }
    floor = y;
  }
}

/// One series over the kept frames, as Unity's Profiler charts and
/// Unreal's stat graphs draw them: its values, the line, and, for frame
/// time, guides at the 60 and 30 fps budgets so a spike past one reads at
/// a glance.
void draw_series_graph(const char *label, FrameSeries series,
                       const SeriesUnit &unit, bool frameBudgets) noexcept {
  FrameSeries plotted = series;
  const FrameSeriesSummary summary = frame_history_summary(series);
  // The scale holds the tallest frame kept, and both budgets when they
  // are graphed, so the guides always sit inside the plot.
  float scaleMax = summary.maximum * 1.1F;
  if (frameBudgets && (scaleMax < 36.0F)) {
    scaleMax = 36.0F;
  }
  if (scaleMax <= 0.0F) {
    scaleMax = 1.0F;
  }
  draw_series_heading(label, summary, unit);
  ImGui::PlotLines("##graph", &plot_value, &plotted,
                   static_cast<int>(frame_history_count()), 0, nullptr, 0.0F,
                   scaleMax, ImVec2(-1.0F, ImGui::GetTextLineHeight() * 4.0F));
  if (frameBudgets) {
    draw_frame_budgets(scaleMax);
  }
}

/// The kept frames as graphs, newest on the right.
void draw_frame_graphs() noexcept {
  ImGui::PushID("frame_graphs");
  ImGui::PushID(0);
  draw_series_graph("Frame time (CPU)", FrameSeries::FrameMs,
                    {" ms", 2, kFrameTimeHelp}, true);
  ImGui::PopID();
  ImGui::PushID(1);
  draw_series_graph("Draw calls", FrameSeries::DrawCalls, {"", 0}, false);
  ImGui::PopID();
  ImGui::PushID(2);
  draw_series_graph("Memory", FrameSeries::MemoryMb, {" MB"}, false);
  ImGui::PopID();
  ImGui::PushID(3);
  draw_series_graph("Job utilization (%)", FrameSeries::JobUtilizationPct,
                    {"%"}, false);
  ImGui::PopID();
  ImGui::PopID();
}

/// One label and value row of a two-column table, with `help`, "" for none,
/// on the label's hover; a value the device cannot measure reads "not
/// measured" rather than a zero.
void stat_row(const char *label, const char *value, bool measured,
              const char *help = "") noexcept {
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  ImGui::TextUnformatted(label);
  if (help[0] != '\0') {
    show_item_tooltip("%s", help);
  }
  ImGui::TableSetColumnIndex(1);
  if (measured) {
    ImGui::TextUnformatted(value);
  } else {
    ImGui::TextDisabled("not measured");
  }
}

/// The frame's numbers as a label and value table.
void draw_frame_table(const core::EngineStats &stats) noexcept {
  if (!ImGui::BeginTable("##frame", 2, ImGuiTableFlags_SizingFixedFit)) {
    return;
  }
  char value[64] = {};
  std::snprintf(value, sizeof(value), "%.1f fps",
                static_cast<double>(stats.fps));
  stat_row("Frame rate", value, true);
  std::snprintf(value, sizeof(value), "%.3f ms",
                static_cast<double>(stats.frameTimeMs));
  stat_row("Frame time (CPU)", value, true, kFrameTimeHelp);
  const renderer::GpuTimes gpuTimes = renderer::gpu_profiler_times();
  std::snprintf(value, sizeof(value), "%.3f ms",
                static_cast<double>(gpuTimes.frame.averageMs));
  stat_row("Frame time (GPU)", value, gpuTimes.frames > 0U, kGpuTimeHelp);
  std::snprintf(value, sizeof(value), "%u", stats.drawCalls);
  stat_row("Draw calls", value, true);
  std::snprintf(value, sizeof(value), "%llu",
                static_cast<unsigned long long>(stats.triCount));
  stat_row("Triangles", value, true);
  std::snprintf(value, sizeof(value), "%zu", stats.entityCount);
  stat_row("Entities", value, true);
  std::snprintf(value, sizeof(value), "%.2f MB",
                static_cast<double>(stats.memoryUsedMb));
  stat_row("Memory", value, true);
  std::snprintf(value, sizeof(value), "%.2f MB",
                static_cast<double>(stats.gpuTextureBytes) / (1024.0 * 1024.0));
  stat_row("GPU textures", value, true);
  const renderer::RendererFrameStats render =
      renderer::renderer_get_last_frame_stats();
  std::snprintf(value, sizeof(value), "%.2f MB",
                static_cast<double>(render.gpuBufferBytes) / (1024.0 * 1024.0));
  stat_row("GPU buffers", value, true);
  std::snprintf(
      value, sizeof(value), "%.0f of %.0f MB",
      static_cast<double>(render.driverMemoryBytes) / (1024.0 * 1024.0),
      static_cast<double>(render.driverMemoryBudgetBytes) / (1024.0 * 1024.0));
  stat_row("GPU memory (driver)", value, render.driverMemoryBudgetBytes > 0U);
  std::snprintf(value, sizeof(value), "%u of %u", render.framePasses,
                render.framePassBudget);
  stat_row("Frame passes", value, render.framePassBudget > 0U);
  std::snprintf(value, sizeof(value), "%.2f%%",
                static_cast<double>(stats.jobUtilizationPct));
  stat_row("Job utilization", value, true);
  std::snprintf(value, sizeof(value), "%.3f ms",
                static_cast<double>(stats.gpuSceneMs));
  stat_row("GPU scene", value, stats.gpuTimingAvailable);
  std::snprintf(value, sizeof(value), "%.3f ms",
                static_cast<double>(stats.gpuTonemapMs));
  stat_row("GPU tonemap", value, stats.gpuTimingAvailable);
  ImGui::EndTable();
}

/// Opens a table of names and bars, the names' column `nameWidth` wide; true
/// when bar_row may fill it and ImGui::EndTable must close it.
bool begin_bar_table(const char *id, float nameWidth) noexcept {
  if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_None)) {
    return false;
  }
  ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, nameWidth);
  ImGui::TableSetupColumn("Bar", ImGuiTableColumnFlags_WidthStretch);
  return true;
}

/// One row of that table: `name`, then a bar `share` of the column long with
/// `value` on it, or "not measured" for a null value, so that a zero is
/// always a measurement.
void bar_row(const char *name, float share, const char *value) noexcept {
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  // A bar is taller than a line of text: the name sits on its middle.
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(name);
  ImGui::TableSetColumnIndex(1);
  if (value == nullptr) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("not measured");
  } else {
    ImGui::ProgressBar(share, ImVec2(-1.0F, 0.0F), value);
  }
}

/// What a GPU pass's row is called, as a graphics debugger's capture calls
/// the pass.
std::array<char, 64>
gpu_pass_name(const renderer::GpuPassLabel &label) noexcept {
  std::array<char, 64> name{};
  std::snprintf(name.data(), name.size(), "%s: %s", label.view, label.pass);
  return name;
}

/// One pass's row of the GPU table: its share of `frameMs`, and on hover what
/// the average hides.
void gpu_time_row(const char *name, const renderer::GpuPassTime &time,
                  float frameMs) noexcept {
  char value[64] = {};
  std::snprintf(value, sizeof(value), "%.3f ms",
                static_cast<double>(time.averageMs));
  bar_row(name, (frameMs > 0.0F) ? (time.averageMs / frameMs) : 0.0F, value);
  show_item_tooltip("%.3f ms in the last frame, %.3f ms at most",
                    static_cast<double>(time.lastMs),
                    static_cast<double>(time.peakMs));
}

/// What a CPU scope's row is called: its name, set in under the scope it runs
/// in and marked when it is a job, which has no such scope.
std::array<char, 96>
cpu_scope_name(const core::CpuScopeTime &scope) noexcept {
  std::array<char, 96> name{};
  std::snprintf(name.data(), name.size(), "%*s%s%s",
                static_cast<int>(2U * scope.depth), "", scope.name,
                scope.job ? " (job)" : "");
  return name;
}

/// Memory by subsystem: each tag's name, and its share of the largest as a
/// bar.
void draw_memory_table() noexcept {
  std::array<core::MemTagSnapshot, core::kMemTagCount> snaps =
      std::array<core::MemTagSnapshot, core::kMemTagCount>();
  const std::size_t count =
      core::mem_tracker_snapshot(snaps.data(), snaps.size());
  float maxBytes = 1.0F;
  float nameWidth = 0.0F;
  for (std::size_t i = 0U; i < count; ++i) {
    const float bytes = static_cast<float>(
        snaps[i].currentBytes > 0 ? snaps[i].currentBytes : 0);
    maxBytes = (bytes > maxBytes) ? bytes : maxBytes;
    const float width = ImGui::CalcTextSize(core::mem_tag_name(snaps[i].tag)).x;
    nameWidth = (width > nameWidth) ? width : nameWidth;
  }
  if (!begin_bar_table("##memory", nameWidth)) {
    return;
  }
  for (std::size_t i = 0U; i < count; ++i) {
    const float bytes = static_cast<float>(
        snaps[i].currentBytes > 0 ? snaps[i].currentBytes : 0);
    char label[64] = {};
    std::snprintf(label, sizeof(label), "%.2f MB",
                  static_cast<double>(bytes / (1024.0F * 1024.0F)));
    bar_row(core::mem_tag_name(snaps[i].tag), bytes / maxBytes,
            snaps[i].reported ? label : nullptr);
  }
  ImGui::EndTable();
}

/// Why the GPU section lists no passes; "" when it lists them.
const char *no_gpu_passes_reason(renderer::GpuTimesState state) noexcept {
  switch (state) {
  case renderer::GpuTimesState::Unsupported:
    return "This render device times no passes.";
  case renderer::GpuTimesState::Off:
  case renderer::GpuTimesState::Waiting:
    return "Waiting for the first times...";
  case renderer::GpuTimesState::Measured:
    break;
  }
  return "";
}

} // namespace

void register_stats_cvars() noexcept {
  static_cast<void>(core::cvar_register_bool(
      kShowStatsCvar, false,
      "Show the editor's stats overlay over the Game view (the Scene view "
      "while the Game view is hidden); the toolbar's Stats toggle"));
}

void draw_cpu_times(const core::CpuTimes &times) noexcept {
  if (times.frames == 0U) {
    return;
  }
  float nameWidth = 0.0F;
  for (const core::CpuScopeTime &scope : times.scopes) {
    nameWidth = std::max(
        nameWidth, ImGui::CalcTextSize(cpu_scope_name(scope).data()).x);
  }
  ImGui::Text("Averages of %u frames of %.3f ms", times.frames,
              static_cast<double>(times.averageMs));
  if (times.dropped > 0U) {
    ImGui::TextDisabled("%u scopes had no room and are left out",
                        times.dropped);
  }
  if (!begin_bar_table("##cpu", nameWidth)) {
    return;
  }
  for (const core::CpuScopeTime &scope : times.scopes) {
    char value[64] = {};
    std::snprintf(value, sizeof(value), "%.3f ms",
                  static_cast<double>(scope.averageMs));
    bar_row(cpu_scope_name(scope).data(),
            (times.averageMs > 0.0F) ? (scope.averageMs / times.averageMs)
                                     : 0.0F,
            value);
    show_item_tooltip("%.1f runs a frame, %.3f ms at most in one, %.3f ms the "
                      "longest run",
                      static_cast<double>(scope.runs),
                      static_cast<double>(scope.peakMs),
                      static_cast<double>(scope.longestMs));
  }
  ImGui::EndTable();
}

void draw_gpu_times(const renderer::GpuTimes &times) noexcept {
  if (const char *reason = no_gpu_passes_reason(times.state);
      reason[0] != '\0') {
    ImGui::TextDisabled("%s", reason);
    return;
  }
  constexpr const char *kFrameName = "Whole frame";
  float nameWidth = ImGui::CalcTextSize(kFrameName).x;
  for (const renderer::GpuPassTime &time : times.passes) {
    const float width =
        ImGui::CalcTextSize(gpu_pass_name(time.label).data()).x;
    nameWidth = std::max(nameWidth, width);
  }
  if (!begin_bar_table("##gpu", nameWidth)) {
    return;
  }
  gpu_time_row(kFrameName, times.frame, times.frame.averageMs);
  for (const renderer::GpuPassTime &time : times.passes) {
    gpu_time_row(gpu_pass_name(time.label).data(), time,
                 times.frame.averageMs);
  }
  ImGui::EndTable();
}

void draw_profiler_panel(const core::EngineStats &stats) noexcept {
  if (!begin_panel(EditorPanel::Profiler)) {
    return;
  }
  renderer::gpu_profiler_request_times();

  if (section_header("Frames", Symbol::Stats)) {
    draw_frame_graphs();
  }
  if (section_header("This frame", Symbol::Clock)) {
    draw_frame_table(stats);
  }
  if (section_header("CPU", Symbol::Terminal)) {
    draw_profiler_flame_graph();
    draw_cpu_times(core::profiler_cpu_times());
  }
  if (section_header("GPU", Symbol::Mesh)) {
    draw_gpu_times(renderer::gpu_profiler_times());
  }
  if (section_header("Memory by Subsystem", Symbol::Variable)) {
    draw_memory_table();
  }

  ImGui::End();
}

namespace {

/// The overlay's numbers, each beside its name.
void draw_overlay_numbers(const core::EngineStats &stats) noexcept {
  if (!ImGui::BeginTable("##numbers", 2, ImGuiTableFlags_SizingFixedFit)) {
    return;
  }
  char value[64] = {};
  std::snprintf(value, sizeof(value), "%.1f fps",
                static_cast<double>(stats.fps));
  stat_row("Frame rate", value, true);
  std::snprintf(value, sizeof(value), "%.2f ms",
                static_cast<double>(stats.frameTimeMs));
  stat_row("Frame time (CPU)", value, true);
  std::snprintf(value, sizeof(value), "%u", stats.drawCalls);
  stat_row("Draw calls", value, true);
  std::snprintf(value, sizeof(value), "%llu",
                static_cast<unsigned long long>(stats.triCount));
  stat_row("Triangles", value, true);
  std::snprintf(value, sizeof(value), "%zu", stats.entityCount);
  stat_row("Entities", value, true);
  std::snprintf(value, sizeof(value), "%.1f MB",
                static_cast<double>(stats.memoryUsedMb));
  stat_row("Memory", value, true);
  const std::uint64_t gpuBytes =
      stats.gpuTextureBytes +
      renderer::renderer_get_last_frame_stats().gpuBufferBytes;
  std::snprintf(value, sizeof(value), "%.1f MB",
                static_cast<double>(gpuBytes) / (1024.0 * 1024.0));
  stat_row("GPU memory", value, true);
  ImGui::EndTable();
}

} // namespace

void draw_in_game_stats_overlay(const core::EngineStats &stats) noexcept {
  constexpr ImGuiWindowFlags kOverlayFlags =
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
      ImGuiWindowFlags_NoNav;

  // The stats are of the view that is shown, the Game view when both are,
  // so they anchor inside its image.
  ImVec2 overlayPos(editor_px(12.0F), editor_px(44.0F));
  const EditorSession &session = editor_session();
  if (session.gameViewShown && (session.gameViewScreenSize.x > 0.0F) &&
      (session.gameViewScreenSize.y > 0.0F)) {
    overlayPos = ImVec2(session.gameViewScreenPos.x + editor_px(12.0F),
                        session.gameViewScreenPos.y + editor_px(12.0F));
  } else if ((session.sceneViewportScreenSize.x > 0.0F) &&
             (session.sceneViewportScreenSize.y > 0.0F)) {
    overlayPos = session.sceneStatsPos;
  }
  // Little of the scene shows through, so the numbers read over any of it.
  ImGui::SetNextWindowBgAlpha(0.85F);
  ImGui::SetNextWindowPos(overlayPos, ImGuiCond_Always);
  if (!ImGui::Begin("##InGameStatsOverlay", nullptr, kOverlayFlags)) {
    ImGui::End();
    return;
  }

  draw_overlay_numbers(stats);

  ImGui::End();
}

} // namespace engine::editor

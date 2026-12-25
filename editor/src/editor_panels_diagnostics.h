// Declares the editor's two stats surfaces: the Profiler window (frame
// numbers, CPU flame graph by thread, CPU time by stage and job, GPU time by
// pass, memory by subsystem) and the lightweight overlay over the Game or
// Scene view. Both are off until asked for.

#pragma once

#include "engine/core/cpu_times.h"
#include "engine/core/engine_stats.h"
#include "engine/renderer/gpu_times.h"

namespace engine::editor {

/// The cvar that shows the stats overlay (the toolbar's Stats toggle,
/// saved as ShowStats=).
inline constexpr const char *kShowStatsCvar = "r_showStats";

/// Registers r_showStats, off by default. Called before the layout is
/// read, since a stored line sets it.
void register_stats_cvars() noexcept;
/// Draws the Profiler while it is open (editor_panel_windows.h), and keeps
/// the render device timing its passes for as long.
void draw_profiler_panel(const core::EngineStats &stats) noexcept;
/// Draws the averages of the Profiler's CPU section: each stage, job and step
/// under the one it runs in, as a bar of its share of the frame's time.
/// Nothing before a frame is measured. Inside a window.
void draw_cpu_times(const core::CpuTimes &times) noexcept;
/// Draws the Profiler's GPU section: the frame's average GPU time and each
/// pass's, as a bar of its share of the frame's, or why there are none.
/// Inside a window.
void draw_gpu_times(const renderer::GpuTimes &times) noexcept;
/// Draws the minimal stats overlay; the caller draws it only while
/// r_showStats (the toolbar's Stats toggle) is set.
void draw_in_game_stats_overlay(const core::EngineStats &stats) noexcept;

} // namespace engine::editor

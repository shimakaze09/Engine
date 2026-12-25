// Declares engine stats types and APIs for the Engine core engine.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::core {

/// Frame-level engine counters shown by the stats overlay.
struct EngineStats final {
  float fps = 0.0F;
  float frameTimeMs = 0.0F;
  std::uint32_t drawCalls = 0U;
  std::uint64_t triCount = 0U;
  std::size_t entityCount = 0U;
  float memoryUsedMb = 0.0F;
  /// The bytes the render device's textures hold, render targets'
  /// included, by the renderer's account of each one's storage.
  std::uint64_t gpuTextureBytes = 0U;
  float gpuSceneMs = 0.0F;
  float gpuTonemapMs = 0.0F;
  /// False when the render device cannot measure GPU pass times, so the
  /// two timings above read 0 without being a measurement.
  bool gpuTimingAvailable = false;
  float jobUtilizationPct = 0.0F;
  /// Jobs last frame ran, and how many times one of its threads found the
  /// queue of ready jobs held by another and waited for it. Nearly as many
  /// waits as jobs say that the jobs are too small for the threads that
  /// share them.
  std::uint64_t jobsExecuted = 0U;
  std::uint64_t queueContentionCount = 0U;
  /// Draws render prep could not fit into a command buffer last frame; a
  /// nonzero value means the frame was drawn incomplete.
  std::uint32_t droppedDrawCommands = 0U;
  /// Point and spot lights submitted with last frame's draw list; both
  /// are collected from the same mutation epoch.
  std::uint32_t sceneLights = 0U;
  /// Draw commands the main camera saw last frame, and the camera-culled
  /// commands render prep kept for the shadow passes (a sweep along the
  /// light reaches the view, or a casting local light's range), for scene
  /// captures (a capture camera sees them), and for reflection probes (a
  /// probe's capture sphere reaches them).
  std::uint32_t drawCommands = 0U;
  std::uint32_t offscreenShadowCasters = 0U;
  std::uint32_t captureOnlyDraws = 0U;
  std::uint32_t reflectionProbeDraws = 0U;
  /// The kinds of draw the pipeline warm-up has drawn once, off screen, so
  /// that nothing of theirs is left to compile when they come into view, and
  /// those it has found in the scene and not drawn yet. Both 0 while
  /// r_pipeline_warmup is off or the device draws nothing.
  std::uint32_t drawKindsReady = 0U;
  std::uint32_t drawKindsWaiting = 0U;
  /// Whether it has looked through the whole scene without finding another
  /// and none waits. An asset still loading may yet bring one.
  bool drawKindsSettled = false;
  /// Hot-reload polls the frame ran over the watched shaders and scripts:
  /// at most one per poll interval while an editor is attached, none in a
  /// player.
  std::uint32_t hotReloadPolls = 0U;
  /// Fixed simulation steps last frame ran (0 while paused or stopped).
  std::uint32_t fixedSteps = 0U;
  /// Blend factor render prep used between the previous and current step
  /// poses (1 when the frame presented the current pose unblended).
  float interpolationAlpha = 1.0F;
};

/// Resets this object back to its reusable empty state for engine stats
/// (mutex-guarded; safe from any thread).
void reset_engine_stats() noexcept;
/// Publishes a whole-struct snapshot (mutex-guarded; safe from any thread).
void set_engine_stats(const EngineStats &stats) noexcept;
/// Consistent snapshot of the last published stats (mutex-guarded; a reader
/// never observes a torn mix of two publications).
EngineStats get_engine_stats() noexcept;

} // namespace engine::core

// Declares engine pipeline types and APIs for the Engine runtime world.

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace engine {

namespace runtime {
class World;
class SceneNavigation;

/// Processes a queued script scene operation, if one exists.
/// Returns false when a pending operation exists but cannot be applied;
/// the request is then consumed after that one attempt (one diagnostic,
/// the live World untouched) rather than retried every frame, so a new
/// outcome needs a new request.
bool process_pending_scene_op(World &world) noexcept;
} // namespace runtime

/// Decomposed engine main-loop pipeline.
///
/// Each frame is split into named stages (input, play transitions, timing,
/// scripting, assets, hot-reload, audio, simulation, camera, render-prep
/// graph, post-frame, measure, render, scene commit, diagnostics, cleanup,
/// pacing). The simulation stage runs each of the frame's fixed steps whole
/// before the next: its on_fixed_tick, navigation agents, animation, then
/// its physics, so a step's gameplay reads what the step before simulated.
/// The camera stage runs between the last fixed step and render prep so
/// culling and interpolation consume the frame's own camera. A pending
/// script scene operation commits only after the render stage has
/// submitted the frame, so every scene-derived input to one submission
/// (camera, prepared draws, lights, capture requests) comes from a single
/// World content epoch.
/// EnginePipeline owns the per-run resources
/// (World, CommandBuffer, AssetDatabase, ...) and executes one frame at a time.
///
/// Typical usage (from engine::run):
///   EnginePipeline pipeline;
///   if (!pipeline.initialize(maxFrames)) return;
///   while (pipeline.execute_frame()) {}
///   pipeline.teardown();
/// How many of a World's mesh components there are, and how many of them
/// have their mesh loaded and Ready to draw.
struct MeshReadiness final {
  std::size_t meshComponents = 0U;
  std::size_t ready = 0U;
};

class EnginePipeline final {
public:
  EnginePipeline() noexcept;
  /// Closes a run that is still open, so the aliases a run publishes never
  /// outlive the storage they name.
  ~EnginePipeline() noexcept;

  EnginePipeline(const EnginePipeline &) = delete;
  EnginePipeline &operator=(const EnginePipeline &) = delete;

  /// Allocate runtime resources (World, renderers, assets, bootstrap scene).
  /// Must be called after engine::bootstrap().  A pipeline holds one run at
  /// a time: a run this pipeline still holds is closed before the
  /// replacement allocates, so the two never overlap. The run ends by itself
  /// after `maxFrames` frames, not counting those a player's first scene is
  /// held back for; 0 sets no limit.
  /// Returns false on allocation or subsystem failure.
  bool initialize(std::uint32_t maxFrames) noexcept;

  /// Execute one frame.  Returns true if the loop should continue, false to
  /// exit (max-frame reached, platform quit, or fatal error).  A frame that
  /// ends the loop, unless by an error, has ended a live play session as
  /// Stop does: on_end_play has run.
  bool execute_frame() noexcept;

  /// True when the loop exited because a frame stage failed fatally.
  bool had_fatal_error() const noexcept;

  /// The World's mesh components and how many are Ready, counted now, so a
  /// caller can wait for a scene's meshes to load; both zero before
  /// initialize() and after teardown(). Walks every mesh component: call
  /// it between frames, from the main thread, never every frame of a run.
  MeshReadiness mesh_readiness() const noexcept;

  /// The navigation meshes the World's surfaces name, as of the last
  /// frame; null before initialize() and after teardown().
  const runtime::SceneNavigation *scene_navigation() const noexcept;

  /// Replaces the wall clock as the source of each playing frame's delta:
  /// every frame accumulates exactly `seconds` until the override is
  /// cleared, so a test or a replay simulates the same fixed-step counts
  /// on every machine. Survives initialize() and teardown(). Refused
  /// (false, nothing changes) for a negative or non-finite value.
  bool set_frame_delta_override(double seconds) noexcept;
  /// Returns the frame delta to the wall clock.
  void clear_frame_delta_override() noexcept;

  /// Release per-run resources.  Safe to call even if initialize() failed,
  /// and safe to call repeatedly.  Destruction and a replacing initialize()
  /// release the same resources, so calling this is a matter of choosing
  /// when the run ends rather than whether it is closed.
  void teardown() noexcept;

private:
  // Defined only by the test hooks of a build with the tests.
  friend struct EnginePipelineTestAccess;

  struct Impl;
  std::unique_ptr<Impl> m_impl;
  // Negative means the wall clock; kept outside the run so it outlives a
  // teardown and reaches the next initialize().
  double m_frameDeltaOverrideSeconds = -1.0;
};

} // namespace engine

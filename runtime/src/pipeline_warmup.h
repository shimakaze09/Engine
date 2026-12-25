// Declares PipelineWarmup, which makes the device pipelines a scene draws
// with before anything needs them. A device makes a pipeline on the first
// draw that asks for it, and where the driver compiles it there, that frame
// waits: a stall each time something new comes into view. So one draw of
// every kind the World holds (draw_kind_scan.h) goes, once, through the
// renderer's Warmup view, which runs the passes the Game view does into
// targets nobody sees, and one particle of each blend mode and two decals go
// ahead of them all, since those come and go while a game plays.

#pragma once

#include <cstddef>
#include <cstdint>

#include "draw_kind_scan.h"
#include "engine/core/cvar.h"
#include "engine/core/job_system.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/scene_lights.h"
#include "engine/renderer/view_post.h"
#include "warmup_draws.h"

namespace engine::runtime {

/// The warm-up of one run's World, on while r_pipeline_warmup is and the
/// device draws. Fixed storage; allocates nothing. Main thread, but for the
/// job it queues.
class PipelineWarmup final {
public:
  /// Passes a frame must have left for the Warmup view, which comes after
  /// the views people see and before the editor's UI: more than a flush
  /// opens, one that makes targets and clears each in a pass included.
  static constexpr std::uint32_t kPassesPerFlush = 96U;

  PipelineWarmup() noexcept;

  /// Queues the job that looks at the next entities of the World in
  /// `sources`, to run after `after` and before `before`: the frame graph's
  /// jobs that begin the World's render prep and render phases. `sources`
  /// must stay valid until the graph drains. False when the job could not be
  /// queued in order, which leaves the graph unusable.
  bool enqueue_scan(const DrawKindSources &sources, core::JobHandle after,
                    core::JobHandle before) noexcept;

  /// Draws the next kinds found, if any, into the Warmup view, once the
  /// frame's views are flushed; `post` is the Game view's, or null. Every
  /// kind is drawn again when the passes the views run change. Nothing is
  /// drawn on a frame that resets the swapchain, whose off-screen work may
  /// be lost, or on one with fewer than kPassesPerFlush passes left.
  void draw(const renderer::GpuMeshRegistry &meshes,
            const renderer::ViewPostSettings *post) noexcept;

  /// While on, each frame looks at the whole World and draws as many kinds
  /// as fit, whatever the frame then takes: for a scene nobody sees yet.
  void hurry(bool on) noexcept { m_hurried = on; }

  /// Whether the warm-up works at all: there is a device that draws, the
  /// renderer can draw scenes, and the cvar is on.
  bool runs() const noexcept;
  /// Kinds drawn since the passes last changed.
  std::uint32_t kinds_ready() const noexcept { return m_kindsReady; }
  /// Kinds found and not drawn yet.
  std::uint32_t kinds_waiting() const noexcept {
    return static_cast<std::uint32_t>(m_scan.samples().size());
  }
  /// Whether every kind the World holds, as far as its meshes are loaded, has
  /// been drawn.
  bool settled() const noexcept {
    return m_started && m_scan.complete() && m_scan.samples().empty();
  }

private:
  /// What decides which passes draw a scene, and into what.
  struct PassChoice final {
    std::uint64_t stamp = 0U;
    bool motionBlur = false;

    friend bool operator==(const PassChoice &, const PassChoice &) = default;
  };
  struct ScanJob final {
    DrawKindScan *scan = nullptr;
    DrawKindSources sources{};
    std::size_t entities = 0U;
  };

  static void run_scan(void *job) noexcept;
  /// Fills m_draws with the next waiting kinds, but for one whose mesh has
  /// gone, which may be found again; returns how many samples that used up.
  std::size_t gather_kinds(const renderer::GpuMeshRegistry &meshes) noexcept;
  /// Flushes the Warmup view with m_draws, and with one of each effect when
  /// `effects`; false when they must be drawn again.
  bool flush(const renderer::GpuMeshRegistry &meshes,
             const renderer::ViewPostSettings *post, bool effects) noexcept;
  /// Whether a flush whose draws the device kept, or dropped some of, is
  /// done with. A few with drops in a row are not; after them it is, and the
  /// log says once that something was left out.
  bool settle(bool dropped) noexcept;

  core::CVarRef m_enabled{"r_pipeline_warmup"};
  DrawKindScan m_scan{};
  ScanJob m_job{};
  WarmupDraws m_draws{};
  renderer::SceneLightData m_lights{};
  /// The palette posed kinds draw with while no character is animated.
  renderer::SkinPalette m_restPose{};
  PassChoice m_passes{};
  /// Whether the effects were drawn for m_passes, before which no kind is.
  bool m_started = false;
  bool m_hurried = false;
  std::uint32_t m_failedTries = 0U;
  bool m_dropsLogged = false;
  std::uint32_t m_kindsReady = 0U;
};

} // namespace engine::runtime

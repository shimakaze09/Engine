// Implements PipelineWarmup (pipeline_warmup.h).

#include "pipeline_warmup.h"

#include <algorithm>

#include "engine/core/logging.h"
#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/decal_draw.h"
#include "engine/renderer/particle_draw.h"
#include "engine/renderer/render_view.h"

namespace engine::runtime {

namespace {

/// Entities one frame looks at: a round of a full World takes about four
/// seconds at 60 frames a second, and each frame's share is a render-prep
/// job's.
constexpr std::size_t kEntitiesPerFrame = 256U;
/// Kinds one frame draws. Each may have the driver compile several
/// pipelines, so a scene's kinds spread over as many frames.
constexpr std::size_t kKindsPerFrame = 1U;
static_assert(kKindsPerFrame <= WarmupDraws::kMaxKinds);
/// Flushes in a row the device may drop something from before the warm-up
/// goes on without it.
constexpr std::uint32_t kMaxTries = 4U;
/// The Warmup view's width and height in pixels.
constexpr int kViewSize = 64;

/// A decal whose box is mirrored, which its pass draws with the culling of a
/// side the other way round.
constexpr renderer::DecalDraw mirrored_decal() noexcept {
  renderer::DecalDraw decal{};
  decal.boxToWorld.columns[0].x = -1.0F;
  decal.worldToBox.columns[0].x = -1.0F;
  return decal;
}

/// One particle of each blend mode, and a decal beside a mirrored one, where
/// the camera looks.
constexpr renderer::ParticleInstance kParticle{
    {0.0F, 0.0F, 0.0F, 0.1F}, {1.0F, 1.0F, 1.0F, 1.0F}, {}};
constexpr renderer::ParticleBatch kParticleBatches[] = {
    {.blend = renderer::ParticleBlendMode::Alpha, .instanceCount = 1U},
    {.blend = renderer::ParticleBlendMode::Additive, .instanceCount = 1U}};
constexpr renderer::ParticleDrawList kParticles{kParticleBatches, 2U,
                                                &kParticle, 1U};
constexpr renderer::DecalDraw kDecalPair[] = {renderer::DecalDraw{},
                                              mirrored_decal()};
constexpr renderer::DecalDrawList kDecals{kDecalPair, 2U};

/// The Warmup view: three metres in front of the origin, which every draw it
/// is given fills.
renderer::RenderViewDesc
warmup_view(const renderer::ViewPostSettings *post) noexcept {
  renderer::RenderViewDesc view{};
  view.id = renderer::RenderViewId::Warmup;
  view.camera.position = math::Vec3(0.0F, 0.0F, 3.0F);
  view.camera.target = math::Vec3(0.0F, 0.0F, 0.0F);
  view.width = kViewSize;
  view.height = kViewSize;
  view.drawOverlays = false;
  view.post = post;
  return view;
}

/// Whether the frame may still open the passes of a flush.
bool frame_has_room() noexcept {
  const renderer::RenderDevice *device = renderer::render_device();
  return (device->frame_passes_free == nullptr) ||
         (device->frame_passes_free() >= PipelineWarmup::kPassesPerFlush);
}

std::uint64_t dropped_operations() noexcept {
  const renderer::RenderDevice *device = renderer::render_device();
  return (device->debug_stats != nullptr)
             ? device->debug_stats().droppedOperations
             : 0U;
}

} // namespace

// A spot and a point light, each casting a shadow of what stands at the
// origin. No sun: its cascades take the spot map's pipelines, and an atlas
// of their own in each view that has one.
PipelineWarmup::PipelineWarmup() noexcept {
  renderer::SpotLightData &spot = m_lights.spotLights[0];
  spot.position = math::Vec3(0.0F, 0.0F, 3.0F);
  spot.direction = math::Vec3(0.0F, 0.0F, -1.0F);
  spot.color = math::Vec3(1.0F, 1.0F, 1.0F);
  spot.intensity = 1.0F;
  spot.castShadow = true;
  m_lights.spotLightCount = 1U;
  renderer::PointLightData &point = m_lights.pointLights[0];
  point.position = math::Vec3(0.0F, 3.0F, 0.0F);
  point.color = math::Vec3(1.0F, 1.0F, 1.0F);
  point.intensity = 1.0F;
  point.castShadow = true;
  m_lights.pointLightCount = 1U;
  m_restPose.jointCount = renderer::kMaxSkinPaletteJoints;
}

bool PipelineWarmup::runs() const noexcept {
  const renderer::RenderDevice *device = renderer::render_device();
  return (device != nullptr) && device->caps.draws &&
         m_enabled.get_bool(true) &&
         (renderer::scene_rendering_failure() == nullptr);
}

void PipelineWarmup::run_scan(void *job) noexcept {
  const auto *scan = static_cast<const ScanJob *>(job);
  scan->scan->look(scan->sources, scan->entities);
}

bool PipelineWarmup::enqueue_scan(const DrawKindSources &sources,
                                  core::JobHandle after,
                                  core::JobHandle before) noexcept {
  if (!m_started || !runs()) {
    return true;
  }
  m_job.scan = &m_scan;
  m_job.sources = sources;
  m_job.entities = m_hurried ? World::kMaxEntities : kEntitiesPerFrame;
  const core::JobHandle scan = core::submit({&run_scan, &m_job, "warm-up-scan"});
  return core::is_valid_handle(scan) && core::add_dependency(after, scan) &&
         core::add_dependency(scan, before);
}

void PipelineWarmup::draw(const renderer::GpuMeshRegistry &meshes,
                          const renderer::ViewPostSettings *post) noexcept {
  if (!runs() || !frame_has_room() ||
      renderer::device_frame_applies_reset(renderer::render_device())) {
    return;
  }
  const PassChoice passes{renderer::view_pipelines_stamp(),
                          (post != nullptr) && post->motionBlur.enabled};
  if (!m_started || !(passes == m_passes)) {
    m_scan.forget_all();
    m_draws.clear();
    m_kindsReady = 0U;
    m_passes = passes;
    // The view's first image also gives its velocity pass, which measures
    // motion between two, the earlier one.
    m_started = flush(meshes, post, true);
    return;
  }
  const std::size_t used = gather_kinds(meshes);
  if ((m_draws.kinds() == 0U) || flush(meshes, post, false)) {
    m_scan.take(used);
    m_kindsReady += static_cast<std::uint32_t>(m_draws.kinds());
  }
}

std::size_t
PipelineWarmup::gather_kinds(const renderer::GpuMeshRegistry &meshes) noexcept {
  m_draws.clear();
  const std::size_t used =
      std::min(m_hurried ? WarmupDraws::kMaxKinds : kKindsPerFrame,
               m_scan.samples().size());
  for (const DrawKindSample &sample : m_scan.samples().first(used)) {
    const renderer::GpuMesh *mesh =
        renderer::lookup_gpu_mesh(&meshes, sample.mesh);
    if (mesh == nullptr) {
      m_scan.forget(sample.kind);
    } else {
      static_cast<void>(m_draws.add(sample, *mesh));
    }
  }
  return used;
}

bool PipelineWarmup::flush(const renderer::GpuMeshRegistry &meshes,
                           const renderer::ViewPostSettings *post,
                           bool effects) noexcept {
  renderer::RenderViewDesc view = warmup_view(post);
  if (effects) {
    view.particles = &kParticles;
    view.decals = &kDecals;
  }
  const std::uint64_t droppedBefore = dropped_operations();
  const bool noPalettes = renderer::skin_palette_count() == 0U;
  if (noPalettes) {
    renderer::set_skin_palettes(&m_restPose, 1U);
  }
  renderer::flush_renderer_view(view, m_draws.scene(), &meshes, 0.0F, m_lights,
                                m_draws.overlay());
  if (noPalettes) {
    renderer::set_skin_palettes(nullptr, 0U);
  }
  return settle(dropped_operations() != droppedBefore);
}

bool PipelineWarmup::settle(bool dropped) noexcept {
  m_failedTries = dropped ? (m_failedTries + 1U) : 0U;
  if (dropped && (m_failedTries < kMaxTries)) {
    return false;
  }
  if (dropped && !m_dropsLogged) {
    m_dropsLogged = true;
    core::log_message(core::LogLevel::Warning, "engine",
                      "the render device drops part of the pipeline warm-up; "
                      "a frame may stall where something first shows");
  }
  m_failedTries = 0U;
  return true;
}

} // namespace engine::runtime

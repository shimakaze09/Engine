// Declares render prep pipeline types and APIs for the Engine runtime world.

#pragma once

#include <array>
#include <atomic>
#include <cstddef>

#include "engine/core/job_system.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// What the shadow and capture passes can see beyond the main camera:
/// a draw the camera frustum culls still enters the frame, in the
/// auxiliary list, when sweeping its bounds along the directional light
/// by `sweepDistance` reaches the camera frustum, when a shadow-casting
/// local light's range overlaps it, when a capture camera sees it, or when
/// a reflection probe's capture sphere reaches it.
/// `N` culling masks of every render layer: an offscreen view's default.
template <std::size_t N>
constexpr std::array<std::uint32_t, N> every_render_layer() noexcept {
  std::array<std::uint32_t, N> masks{};
  for (std::uint32_t &mask : masks) {
    mask = math::kRenderLayersAll;
  }
  return masks;
}

class SceneInstanceSets;

struct RenderPrepAuxiliaryInputs final {
  struct LocalCaster final {
    math::Vec3 position{};
    float radius = 0.0F;
  };
  bool directionalShadow = false;
  math::Vec3 lightDirection = math::Vec3(0.0F, -1.0F, 0.0F);
  float sweepDistance = 0.0F;
  std::size_t localCasterCount = 0U;
  std::array<LocalCaster, renderer::kMaxPointLights + renderer::kMaxSpotLights>
      localCasters{};
  std::size_t captureCount = 0U;
  std::array<math::Mat4, renderer::kMaxSceneCaptures> captureViewProjections{};
  /// Each capture's culling mask: a draw on none of its layers gets no
  /// capture bit for it.
  std::array<std::uint32_t, renderer::kMaxSceneCaptures> captureMasks =
      every_render_layer<renderer::kMaxSceneCaptures>();
  /// Each probe's capture position and distance, and its culling mask.
  std::size_t probeCount = 0U;
  std::array<LocalCaster, renderer::kMaxReflectionProbes> probeSpheres{};
  std::array<std::uint32_t, renderer::kMaxReflectionProbes> probeMasks =
      every_render_layer<renderer::kMaxReflectionProbes>();
  /// The scatters the views draw as GPU instance sets: render prep leaves
  /// their camera draws to the sets and keeps their instances for these
  /// passes only. Null draws every scatter as commands.
  const SceneInstanceSets *instanceSets = nullptr;
};

/// What render prep must keep beyond the camera frustum for the frame's
/// lights, reflection probes and scene captures: the first directional
/// light's sweep, each shadow-casting local light's range, each probe's
/// capture sphere and each capture camera's view-projection. Counts past
/// the inputs' arrays are dropped. Main thread (a capture's projection
/// reads the device's clip-depth convention); allocates nothing.
RenderPrepAuxiliaryInputs derive_render_prep_auxiliary_inputs(
    const renderer::SceneLightData &lights,
    const renderer::ReflectionProbeRequest *probes, std::size_t probeCount,
    const renderer::SceneCaptureRequest *captures,
    std::size_t captureCount) noexcept;

/// The camera a render prep pass culls and orders its draws for. Culling
/// reads the view-projection; draw order reads the distance of a draw's
/// centre along the view direction, measured over the camera's own near
/// and far planes, which means the same thing under a perspective and an
/// orthographic projection (the clip-space w an orthographic projection
/// gives is 1 everywhere).
struct RenderPrepView final {
  math::Mat4 viewProjection{};
  math::Vec3 eye{};
  /// Unit length.
  math::Vec3 forward = math::Vec3(0.0F, 0.0F, -1.0F);
  float nearPlane = 0.1F;
  float farPlane = 100.0F;
  /// The render layers the view draws: a mesh on none of them is left out
  /// of its camera pass and its shadow maps, and still reaches the scene
  /// captures and reflection probes that see it.
  std::uint32_t cullingMask = math::kRenderLayersAll;
  /// The render layers the view draws over its finished image: a mesh on
  /// one of them carries kPassOverlay alone, in the auxiliary list.
  std::uint32_t overlayMask = 0U;
};

/// The render prep view of `camera` at `aspect`, with the projection and
/// depth range the flush draws it with (renderer::camera_projection_matrix
/// and renderer::camera_depth_range) and its culling mask. Main thread only:
/// the projection reads the device's clip-depth convention.
RenderPrepView make_render_prep_view(const renderer::CameraState &camera,
                                     float aspect) noexcept;

/// Where one view's render prep drew each entity's mesh in its previous
/// frame, so a draw that has moved since carries renderer::kPassVelocity
/// and the model matrix it was drawn with then. Each view keeps its own:
/// the Game and Scene views' render preps run in one job graph, and an
/// entry is written only by the chunk job that owns its entity.
struct DrawMotionHistory final {
  struct Entry final {
    math::Mat4 model{};
    std::uint32_t frame = 0U;
    std::uint32_t generation = 0U;
  };
  std::array<Entry, World::kMaxEntities> entries =
      std::array<Entry, World::kMaxEntities>();
  /// The frame being prepared. Only an entry from the frame before it is
  /// where this view last drew the entity.
  std::uint32_t frame = 0U;
  /// The world and contents the entries describe; a different one leaves
  /// every entry stale.
  const World *world = nullptr;
  std::uint32_t contentEpoch = 0U;
};

/// Inputs for one render-prep chunk job (world span -> local buffer).
struct RenderPrepChunkJobData final {
  const World *world = nullptr;
  std::size_t startIndex = 0U;
  std::size_t count = 0U;
  std::size_t threadCount = 0U;
  renderer::CommandBufferBuilder *localBuffers = nullptr;
  renderer::AssetDatabase *assetDatabase = nullptr;
  const renderer::GpuMeshRegistry *meshRegistry = nullptr;
  std::atomic<bool> *frameGraphFailed = nullptr;
  /// Draws that did not fit a buffer this frame; a full buffer degrades
  /// the frame, it does not fail the graph.
  std::atomic<std::uint32_t> *droppedDrawCommands = nullptr;
  RenderPrepView view{};
  /// The device's clip-depth convention, read on the main thread when the
  /// graph is built: the chunk jobs run on workers, and the render device
  /// is main-thread only.
  bool depthZeroOne = false;
  float interpolationAlpha = 1.0F;
  /// Null disables the auxiliary list (camera-culled draws are dropped).
  const RenderPrepAuxiliaryInputs *auxiliary = nullptr;
  /// The view's motion history, whose entries for this chunk's entities
  /// the job reads and rewrites.
  DrawMotionHistory *motion = nullptr;
};

/// Inputs for the merge job combining per-thread buffers.
struct MergeCommandsJobData final {
  renderer::CommandBufferBuilder *merged = nullptr;
  /// Receives the commands without kPassCamera; null drops them.
  renderer::CommandBufferBuilder *mergedAuxiliary = nullptr;
  renderer::CommandBufferBuilder *localBuffers = nullptr;
  std::size_t threadCount = 0U;
  std::atomic<bool> *frameGraphFailed = nullptr;
  std::atomic<std::uint32_t> *droppedDrawCommands = nullptr;
};

/// Preallocated buffers and job bookkeeping for render prep.
struct RenderPrepPipelineContext final {
  static constexpr std::size_t kMaxFrameThreads = 16U;
  static constexpr std::size_t kMaxChunkJobs = 1024U;

  std::array<renderer::CommandBufferBuilder, kMaxFrameThreads>
      localCommandBuffers{};
  std::array<RenderPrepChunkJobData, kMaxChunkJobs> renderPrepJobData =
      std::array<RenderPrepChunkJobData, kMaxChunkJobs>();
  std::array<core::JobHandle, kMaxChunkJobs> renderPrepJobHandles =
      std::array<core::JobHandle, kMaxChunkJobs>();
  MergeCommandsJobData mergeCommandsJobData{};
  DrawMotionHistory motion{};
};

/// `mergedAuxiliaryBuffer` and `auxiliary` together enable the auxiliary
/// list of camera-culled draws for the shadow and capture passes;
/// either null keeps the frame camera-only. Each call is a new frame of
/// the context's motion history: a mesh drawn last call with another
/// model matrix carries renderer::kPassVelocity and that matrix.
bool enqueue_render_prep_pipeline(
    RenderPrepPipelineContext *context, const World *world,
    renderer::CommandBufferBuilder *mergedCommandBuffer,
    renderer::AssetDatabase *assetDatabase,
    const renderer::GpuMeshRegistry *meshRegistry,
    core::JobHandle renderPrepPhaseHandle, core::JobHandle renderPhaseHandle,
    std::atomic<bool> *frameGraphFailed,
    std::atomic<std::uint32_t> *droppedDrawCommands,
    std::size_t frameThreadCount, std::size_t chunkSize,
    const RenderPrepView &view, float interpolationAlpha,
    core::JobHandle *outMergeHandle,
    renderer::CommandBufferBuilder *mergedAuxiliaryBuffer = nullptr,
    const RenderPrepAuxiliaryInputs *auxiliary = nullptr) noexcept;

} // namespace engine::runtime

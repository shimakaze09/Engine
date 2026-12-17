// Implements render prep pipeline behavior for the Engine runtime world.

#include "engine/runtime/render_prep_pipeline.h"

#include <algorithm>
#include <atomic>
#include <cstddef>

#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/math/aabb.h"
#include "engine/math/frustum.h"
#include "engine/math/mat4.h"
#include "engine/math/sphere.h"
#include "engine/math/transform.h"
#include "engine/math/vec4.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/shadow_map.h"
#include "engine/runtime/mesh_scatter.h"
#include "interpolated_transform.h"
#include "scene_instance_sets.h"

namespace engine::runtime {

namespace {

/// Per-job view of the auxiliary inputs with each capture's frustum
/// planes extracted once.
struct AuxiliaryCulling final {
  const RenderPrepAuxiliaryInputs *inputs = nullptr;
  math::Vec3 sweep{};
  math::Frustum captureFrusta[renderer::kMaxSceneCaptures] = {};
};

void prepare_auxiliary_culling(const RenderPrepAuxiliaryInputs *inputs,
                               bool depthZeroOne,
                               AuxiliaryCulling *out) noexcept {
  out->inputs = inputs;
  if (inputs == nullptr) {
    return;
  }
  out->sweep = math::mul(inputs->lightDirection, inputs->sweepDistance);
  const std::size_t captureCount =
      (inputs->captureCount < renderer::kMaxSceneCaptures)
          ? inputs->captureCount
          : renderer::kMaxSceneCaptures;
  for (std::size_t i = 0U; i < captureCount; ++i) {
    out->captureFrusta[i] = math::frustum_from_view_projection(
        inputs->captureViewProjections[i], depthZeroOne);
  }
}

/// Which scene captures and reflection probes want a draw on `layers`: a
/// capture whose frustum it reaches, a probe whose sphere it does, each
/// only when its culling mask shares a layer with the draw.
std::uint16_t offscreen_pass_mask(const AuxiliaryCulling &aux,
                                  const math::Vec3 &center,
                                  const math::Vec3 &half,
                                  std::uint32_t layers) noexcept {
  std::uint16_t mask = 0U;
  const std::size_t captureCount =
      (aux.inputs->captureCount < renderer::kMaxSceneCaptures)
          ? aux.inputs->captureCount
          : renderer::kMaxSceneCaptures;
  for (std::size_t i = 0U; i < captureCount; ++i) {
    if (((layers & aux.inputs->captureMasks[i]) != 0U) &&
        !math::frustum_excludes_box(aux.captureFrusta[i], center, half)) {
      mask |= static_cast<std::uint16_t>(renderer::kPassCaptureBase
                                         << static_cast<unsigned int>(i));
    }
  }
  const std::size_t probeCount =
      (aux.inputs->probeCount < aux.inputs->probeSpheres.size())
          ? aux.inputs->probeCount
          : aux.inputs->probeSpheres.size();
  for (std::size_t i = 0U; i < probeCount; ++i) {
    const RenderPrepAuxiliaryInputs::LocalCaster &probe =
        aux.inputs->probeSpheres[i];
    if (((layers & aux.inputs->probeMasks[i]) != 0U) &&
        math::sphere_intersects_box({probe.position, probe.radius}, center,
                                    half)) {
      mask |= renderer::kPassReflectionProbe;
      break;
    }
  }
  return mask;
}

/// Which auxiliary passes want a draw on `layers` the camera culled: zero
/// drops it.
std::uint16_t auxiliary_pass_mask(const AuxiliaryCulling &aux,
                                  const math::Frustum &cameraFrustum,
                                  const math::Vec3 &center,
                                  const math::Vec3 &half,
                                  std::uint32_t layers) noexcept {
  if (aux.inputs == nullptr) {
    return 0U;
  }
  std::uint16_t mask = 0U;
  if (aux.inputs->directionalShadow &&
      !math::frustum_excludes_swept_box(cameraFrustum, center, half,
                                        aux.sweep)) {
    mask |= renderer::kPassShadowCaster;
  }
  if ((mask & renderer::kPassShadowCaster) == 0U) {
    const std::size_t casterCount =
        (aux.inputs->localCasterCount < aux.inputs->localCasters.size())
            ? aux.inputs->localCasterCount
            : aux.inputs->localCasters.size();
    for (std::size_t i = 0U; i < casterCount; ++i) {
      const RenderPrepAuxiliaryInputs::LocalCaster &caster =
          aux.inputs->localCasters[i];
      if (math::sphere_intersects_box({caster.position, caster.radius}, center,
                                      half)) {
        mask |= renderer::kPassShadowCaster;
        break;
      }
    }
  }
  return mask | offscreen_pass_mask(aux, center, half, layers);
}

/// Builds the 64-bit draw sort key, MSB→LSB:
/// transparent:1 | shadingModel:7 | texture:20 | mesh:20 | depth:16.
///
/// The shading model sits directly below the transparency bit so opaque
/// draws group into one contiguous run per model. Transparent draws sort
/// back to front first, so there a model recurs wherever depth interleaves
/// it. That is what lets the flush bind one program per run instead of
/// per draw, and it is why the field outranks texture and
/// mesh: a program change costs more than a texture or buffer rebind.
std::uint64_t build_draw_sort_key(const renderer::Material &material,
                                  renderer::MeshHandle runtimeMesh,
                                  const math::Vec3 &center,
                                  const RenderPrepView &view) noexcept {
  const bool transparent = renderer::material_is_transparent(material);
  const std::uint64_t transparentBit =
      transparent ? renderer::kDrawKeyTransparentBit : 0ULL;

  const std::uint64_t shadingModelBits =
      renderer::draw_key_shading_program_bits(
          renderer::material_program_id(material));

  const std::uint64_t textureBits =
      (static_cast<std::uint64_t>(material.albedoTexture.id) &
       renderer::kDrawKeyTextureMask)
      << renderer::kDrawKeyTextureShift;

  const std::uint64_t meshBits = (static_cast<std::uint64_t>(runtimeMesh.id) &
                                  renderer::kDrawKeyMeshMask)
                                 << renderer::kDrawKeyMeshShift;

  // Distance to the view plane, as Unity and Unreal sort translucency: it
  // orders an orthographic view as well as a perspective one, and it is
  // measured over the camera's own depth range, so a far plane past any
  // fixed constant still spreads its draws over the whole field.
  const float viewDepth = math::dot(math::sub(center, view.eye), view.forward);
  const float range = view.farPlane - view.nearPlane;
  float normalizedDepth =
      (range > 0.0F) ? ((viewDepth - view.nearPlane) / range) : 0.0F;
  if (!(normalizedDepth > 0.0F)) {
    normalizedDepth = 0.0F;
  } else if (normalizedDepth > 1.0F) {
    normalizedDepth = 1.0F;
  }
  std::uint16_t depthQuantized =
      static_cast<std::uint16_t>(normalizedDepth * 65535.0F);

  if (transparent) {
    depthQuantized = static_cast<std::uint16_t>(65535U - depthQuantized);
  }

  return transparentBit | shadingModelBits | textureBits | meshBits |
         static_cast<std::uint64_t>(depthQuantized);
}

void mark_graph_failed(std::atomic<bool> *frameGraphFailed) noexcept;

/// Submits a draw to the thread's buffer. A full buffer drops the draw and
/// counts it; it is a per-frame degradation the pipeline reports once and
/// surfaces in EngineStats, never a graph failure — treating it as one
/// made more than kMaxDrawCommands visible draws a fatal run exit.
bool submit_render_command(renderer::CommandBufferBuilder &localBuffer,
                           const renderer::DrawCommand &command,
                           std::atomic<std::uint32_t> *droppedDrawCommands)
    noexcept {
  if (localBuffer.submit(command)) {
    return true;
  }

  if (droppedDrawCommands != nullptr) {
    droppedDrawCommands->fetch_add(1U, std::memory_order_relaxed);
  }
  return false;
}

content::AssetId
fallback_foliage_mesh_asset(const FoliagePatchComponent &foliage,
                            std::uint32_t lodIndex) noexcept {
  if (lodIndex < static_cast<std::uint32_t>(FoliagePatchComponent::kMaxLods)) {
    const content::AssetId selected = foliage.meshAssetIds[lodIndex];
    if (selected != content::kInvalidAssetId) {
      return selected;
    }
  }

  for (std::size_t i = 0U; i < FoliagePatchComponent::kMaxLods; ++i) {
    if (foliage.meshAssetIds[i] != content::kInvalidAssetId) {
      return foliage.meshAssetIds[i];
    }
  }
  return content::kInvalidAssetId;
}

void mark_graph_failed(std::atomic<bool> *frameGraphFailed) noexcept {
  if (frameGraphFailed != nullptr) {
    frameGraphFailed->store(true, std::memory_order_release);
  }
}

/// The material a mesh draws with: its referenced material asset when
/// that resolves, else the component's inline fields, with a referenced
/// scene capture standing in for the albedo texture.
renderer::Material draw_material(const RenderPrepChunkJobData &jobData,
                                 const MeshComponent &meshComponent) noexcept {
  renderer::Material material{};
  const renderer::Material *referenced =
      (meshComponent.materialAssetId != 0ULL)
          ? renderer::find_material_params(jobData.assetDatabase,
                                           meshComponent.materialAssetId)
          : nullptr;
  if (referenced != nullptr) {
    material = *referenced;
  } else {
    material.albedo = meshComponent.albedo;
    material.roughness = meshComponent.roughness;
    material.metallic = meshComponent.metallic;
    material.opacity = meshComponent.opacity;
  }
  // The capture handle is a stable read-only registration, so this is safe
  // from worker threads.
  if (meshComponent.sceneCaptureSourceId != 0U) {
    const Entity captureEntity = jobData.world->find_entity_by_persistent_id(
        meshComponent.sceneCaptureSourceId);
    const std::int32_t captureSlot =
        jobData.world->scene_capture_slot_for_entity(captureEntity);
    const renderer::TextureHandle captureTexture =
        (captureSlot >= 0) ? renderer::scene_capture_texture_handle(
                                 static_cast<std::size_t>(captureSlot))
                           : renderer::kInvalidTextureHandle;
    if (captureTexture != renderer::kInvalidTextureHandle) {
      material.albedoTexture = captureTexture;
    }
  }
  return material;
}

bool same_matrix(const math::Mat4 &a, const math::Mat4 &b) noexcept {
  for (std::size_t c = 0U; c < 4U; ++c) {
    const math::Vec4 &x = a.columns[c];
    const math::Vec4 &y = b.columns[c];
    if ((x.x != y.x) || (x.y != y.y) || (x.z != y.z) || (x.w != y.w)) {
      return false;
    }
  }
  return true;
}

/// The merge job's inputs: the chunk jobs' buffers and counters from
/// `chunks`, merged into `merged` and, when it is not null, `auxiliary`.
MergeCommandsJobData
merge_job_data(const RenderPrepChunkJobData &chunks,
               renderer::CommandBufferBuilder *merged,
               renderer::CommandBufferBuilder *auxiliary) noexcept {
  MergeCommandsJobData data{};
  data.merged = merged;
  data.mergedAuxiliary = auxiliary;
  data.localBuffers = chunks.localBuffers;
  data.threadCount = chunks.threadCount;
  data.frameGraphFailed = chunks.frameGraphFailed;
  data.droppedDrawCommands = chunks.droppedDrawCommands;
  return data;
}

/// Starts the next frame of `history` on `world`: an entry holds where
/// the view last drew its entity only if written the frame before, so new
/// contents, or another world, skip a frame number and leave every entry
/// stale.
void begin_motion_frame(DrawMotionHistory &history,
                        const World &world) noexcept {
  const bool same = (history.world == &world) &&
                    (history.contentEpoch == world.content_epoch());
  history.frame += same ? 1U : 2U;
  history.world = &world;
  history.contentEpoch = world.content_epoch();
}

/// Gives a camera-visible `command` kPassVelocity and the model matrix its
/// view drew it with a frame before when that differs from this one, and
/// records this frame's for the next.
void track_motion(DrawMotionHistory *history, Entity entity,
                  renderer::DrawCommand &command) noexcept {
  if ((history == nullptr) || (entity.index >= history->entries.size())) {
    return;
  }
  DrawMotionHistory::Entry &entry = history->entries[entity.index];
  const bool seen = ((entry.frame + 1U) == history->frame) &&
                    (entry.generation == entity.generation);
  if (seen && ((command.passMask & renderer::kPassCamera) != 0U) &&
      !same_matrix(entry.model, command.modelMatrix)) {
    command.previousModelMatrix = entry.model;
    command.passMask |= renderer::kPassVelocity;
  }
  entry.model = command.modelMatrix;
  entry.frame = history->frame;
  entry.generation = entity.generation;
}

/// What a chunk job culls by: the camera's frustum and culling mask, and
/// the auxiliary passes' inputs.
struct DrawCulling final {
  math::Frustum camera{};
  std::uint32_t cullingMask = math::kRenderLayersAll;
  std::uint32_t overlayMask = 0U;
  AuxiliaryCulling auxiliary{};
};

/// What a draw is, for culling: its world box (`center`, `half`), the
/// render layers it is on and whether it casts shadows.
struct DrawBounds final {
  math::Vec3 center{};
  math::Vec3 half{};
  std::uint32_t layers = math::kRenderLayerDefault;
  bool castShadows = true;
};

/// The pass mask of `draw`: the camera's when the camera sees it, else the
/// auxiliary passes that want it. A draw on none of the camera's layers is
/// the camera's to hide and so casts no shadow in its view; one that casts
/// none is in no shadow map, which a camera-visible draw marks with
/// kPassNoShadow, since the shadow passes take every camera draw. A draw
/// on one of the view's overlay layers is drawn over the finished image
/// and nowhere else: kPassOverlay alone while the camera sees it.
std::uint16_t draw_pass_mask(const DrawCulling &culling,
                             const DrawBounds &draw) noexcept {
  if ((draw.layers & culling.overlayMask) != 0U) {
    return math::frustum_excludes_box(culling.camera, draw.center, draw.half)
               ? std::uint16_t{0U}
               : renderer::kPassOverlay;
  }
  const bool layerVisible = (draw.layers & culling.cullingMask) != 0U;
  std::uint16_t mask = 0U;
  if (layerVisible &&
      !math::frustum_excludes_box(culling.camera, draw.center, draw.half)) {
    mask = renderer::kPassCamera;
  } else {
    mask = auxiliary_pass_mask(culling.auxiliary, culling.camera, draw.center,
                               draw.half, draw.layers);
    if (!layerVisible) {
      mask = static_cast<std::uint16_t>(mask & ~renderer::kPassShadowCaster);
    }
  }
  if (!draw.castShadows) {
    mask = static_cast<std::uint16_t>(mask & ~renderer::kPassShadowCaster);
    if ((mask & renderer::kPassCamera) != 0U) {
      mask |= renderer::kPassNoShadow;
    }
  }
  return mask;
}

/// The material of material slot `slot`: the entity's resolved material
/// for it in `slots`, else `base`, slot 0's.
renderer::Material slot_material(const RenderPrepChunkJobData &jobData,
                                 const MaterialSlotsComponent *slots,
                                 std::uint32_t slot,
                                 const renderer::Material &base) noexcept {
  if ((slots == nullptr) || (slot == 0U) ||
      (slot > MaterialSlotsComponent::kSlots)) {
    return base;
  }
  const std::uint64_t id = slots->materialAssetIds[slot - 1U];
  const renderer::Material *material =
      (id != 0ULL) ? renderer::find_material_params(jobData.assetDatabase, id)
                   : nullptr;
  return (material != nullptr) ? *material : base;
}

/// Submits `command` once for each section of `mesh`, each covering its
/// own run of indices with its slot's material from `slots`, or the
/// command's own without them, and the sort key that material gives at
/// `center`. A full buffer drops a draw and counts it: every later submit
/// into it fails the same way, so the count stays exact.
void submit_mesh_sections(
    const RenderPrepChunkJobData &jobData,
    renderer::CommandBufferBuilder &localBuffer, renderer::DrawCommand command,
    const renderer::GpuMesh &mesh, const math::Vec3 &center,
    const MaterialSlotsComponent *slots = nullptr) noexcept {
  const renderer::Material base = command.material;
  const std::uint32_t sections = std::max(mesh.sectionCount, 1U);
  for (std::uint32_t section = 0U; section < sections; ++section) {
    command.section = static_cast<std::uint8_t>(section);
    if (slots != nullptr) {
      const std::uint32_t slot =
          renderer::mesh_section(mesh, section).materialSlot;
      command.material = slot_material(jobData, slots, slot, base);
      command.sortKey.value = build_draw_sort_key(
          command.material, command.mesh, center, jobData.view);
    }
    static_cast<void>(submit_render_command(localBuffer, command,
                                            jobData.droppedDrawCommands));
  }
}

/// Culls the entity's mesh by its own bounds under its transform (what is
/// drawn, not a unit cube or a collider that may be smaller or offset) and
/// submits its draw when a pass wants it. The handle is peeked first so a
/// culled mesh does not count as used this frame.
void emit_mesh_draw(const RenderPrepChunkJobData &jobData,
                    renderer::CommandBufferBuilder &localBuffer, Entity entity,
                    const WorldTransform &transform,
                    const MeshComponent &meshComponent,
                    const DrawCulling &culling) noexcept {
  const renderer::MeshHandle peekedMesh = renderer::peek_mesh_asset(
      jobData.assetDatabase, meshComponent.meshAssetId);
  const renderer::GpuMesh *peeked =
      (peekedMesh != renderer::kInvalidMeshHandle)
          ? renderer::lookup_gpu_mesh(jobData.meshRegistry, peekedMesh)
          : nullptr;
  if (peeked == nullptr) {
    return;
  }
  DrawBounds draw{};
  math::transform_aabb(transform.matrix, peeked->boundsCenter,
                       peeked->boundsHalfExtents, &draw.center, &draw.half);
  draw.layers = meshComponent.layers;
  draw.castShadows = meshComponent.castShadows;
  const math::Vec3 &center = draw.center;
  const std::uint16_t passMask = draw_pass_mask(culling, draw);
  const renderer::MeshHandle runtimeMesh = (passMask != 0U)
      ? renderer::resolve_mesh_asset(jobData.assetDatabase,
                                     meshComponent.meshAssetId)
      : renderer::kInvalidMeshHandle;
  const renderer::GpuMesh *mesh =
      (runtimeMesh != renderer::kInvalidMeshHandle)
          ? renderer::lookup_gpu_mesh(jobData.meshRegistry, runtimeMesh)
          : nullptr;
  if (mesh == nullptr) {
    return;
  }
  renderer::DrawCommand command{};
  command.entity = entity.index;
  command.mesh = runtimeMesh;
  command.material = draw_material(jobData, meshComponent);
  command.modelMatrix = interpolated_world_matrix(
      *jobData.world, entity, transform, jobData.interpolationAlpha);
  static_assert(renderer::kInvalidSkinPalette == kInvalidAnimSlot,
                "paletteSlot passes through to DrawCommand unchanged, so the "
                "two invalid sentinels must stay numerically equal");
  const AnimationComponent *animation =
      jobData.world->get_animation_component_ptr(entity);
  if (animation != nullptr) {
    command.skinPalette = animation->paletteSlot;
  }
  command.sortKey.value =
      build_draw_sort_key(command.material, runtimeMesh, center, jobData.view);
  command.passMask = passMask;
  command.layers = meshComponent.layers;
  command.receiveShadows = meshComponent.receiveShadows;
  track_motion(jobData.motion, entity, command);
  submit_mesh_sections(jobData, localBuffer, command, *mesh, center,
                       jobData.world->get_material_slots_ptr(entity));
}

/// The mesh LOD `lodIndex` of `foliage` draws with, resolved, and its
/// handle in *outHandle; nullptr when it has none or it is not loaded.
const renderer::GpuMesh *
foliage_lod_mesh(const RenderPrepChunkJobData &jobData,
                 const FoliagePatchComponent &foliage, std::uint32_t lodIndex,
                 renderer::MeshHandle *outHandle) noexcept {
  const content::AssetId meshAsset =
      fallback_foliage_mesh_asset(foliage, lodIndex);
  if (meshAsset == content::kInvalidAssetId) {
    return nullptr;
  }
  *outHandle = renderer::resolve_mesh_asset(jobData.assetDatabase, meshAsset);
  return (*outHandle != renderer::kInvalidMeshHandle)
             ? renderer::lookup_gpu_mesh(jobData.meshRegistry, *outHandle)
             : nullptr;
}

/// The draw of foliage instance `instance` at LOD `lodIndex` under
/// `model`, for the passes in `passMask`: the patch's material and the
/// instance's sway. A swaying instance moves every frame its view sees
/// it, so it carries kPassVelocity and the velocity pass replays the sway
/// from the previous frame's time; its patch's own motion is not tracked,
/// so both frames take this model matrix.
renderer::DrawCommand foliage_draw(const FoliagePatchComponent &foliage,
                                   const FoliageInstance &instance,
                                   std::uint32_t lodIndex,
                                   const math::Mat4 &model,
                                   std::uint16_t passMask) noexcept {
  renderer::DrawCommand command{};
  command.passMask = passMask;
  // Foliage is on the default render layer.
  command.layers = math::kRenderLayerDefault;
  command.material.albedo = foliage.albedo;
  command.material.roughness = foliage.roughness;
  command.material.metallic = foliage.metallic;
  command.material.opacity = foliage.opacity;
  command.modelMatrix = model;
  command.foliageWindStrength = foliage.windStrength;
  command.foliageWindFrequency = foliage.windFrequency;
  command.foliageWindPhase = instance.phase;
  command.foliageLodIndex = lodIndex;
  if ((foliage.windStrength > 0.0F) &&
      ((passMask & renderer::kPassCamera) != 0U)) {
    command.passMask |= renderer::kPassVelocity;
    command.previousModelMatrix = model;
  }
  return command;
}

/// Submits each instance of `foliage`, on the default render layer and
/// casting shadows, that a pass wants: its LOD's mesh under the instance's
/// offset and scale in the patch's transform, culled by bounds the wind
/// sway can reach.
void emit_foliage_draws(const RenderPrepChunkJobData &jobData,
                        renderer::CommandBufferBuilder &localBuffer,
                        Entity entity, const WorldTransform &transform,
                        const FoliagePatchComponent &foliage,
                        const DrawCulling &culling) noexcept {
  std::uint32_t instanceCount = foliage.instanceCount;
  if (instanceCount >
      static_cast<std::uint32_t>(FoliagePatchComponent::kMaxInstances)) {
    instanceCount =
        static_cast<std::uint32_t>(FoliagePatchComponent::kMaxInstances);
  }

  for (std::uint32_t instanceIndex = 0U; instanceIndex < instanceCount;
       ++instanceIndex) {
    const FoliageInstance &instance = foliage.instances[instanceIndex];
    std::uint32_t lodIndex = instance.lodIndex;
    if (lodIndex >=
        static_cast<std::uint32_t>(FoliagePatchComponent::kMaxLods)) {
      lodIndex = 0U;
    }

    renderer::MeshHandle runtimeMesh = renderer::kInvalidMeshHandle;
    const renderer::GpuMesh *mesh =
        foliage_lod_mesh(jobData, foliage, lodIndex, &runtimeMesh);
    if (mesh == nullptr) {
      continue;
    }

    const float safeScale = (instance.scale > 0.0F) ? instance.scale : 1.0F;
    const math::Mat4 instanceLocal =
        math::compose_trs(instance.offset, math::Quat(),
                          math::Vec3(safeScale, safeScale, safeScale));
    const math::Mat4 model = math::mul(transform.matrix, instanceLocal);
    // Foliage is on the default render layer and casts shadows.
    DrawBounds draw{};
    renderer::draw_world_bounds(model, mesh->boundsCenter,
                                mesh->boundsHalfExtents, foliage.windStrength,
                                &draw.center, &draw.half);
    const math::Vec3 &center = draw.center;
    const std::uint16_t passMask = draw_pass_mask(culling, draw);
    if (passMask == 0U) {
      continue;
    }

    renderer::DrawCommand command =
        foliage_draw(foliage, instance, lodIndex, model, passMask);
    command.entity = entity.index;
    command.mesh = runtimeMesh;
    command.sortKey.value = build_draw_sort_key(command.material, runtimeMesh,
                                                center, jobData.view);
    submit_mesh_sections(jobData, localBuffer, command, *mesh, center);
  }
}

/// The pass mask of a scatter instance its GPU instance set draws for the
/// camera: the passes other than the camera's that want it, other than the
/// reflection probe's, which culls the set itself, and other than the
/// scene captures', whose views draw the set too when the camera culls it
/// (one on none of its layers it does not), as draw_pass_mask gives a
/// draw the camera does not see, a caster marked kPassSetInstance since
/// the set casts into the directional cascades. An instance on an overlay
/// layer keeps draw_pass_mask's, which the set leaves to it.
std::uint16_t set_instance_pass_mask(const DrawCulling &culling,
                                     const DrawBounds &draw) noexcept {
  if ((draw.layers & culling.overlayMask) != 0U) {
    return draw_pass_mask(culling, draw);
  }
  const bool cameraSees = (draw.layers & culling.cullingMask) != 0U;
  std::uint16_t mask = auxiliary_pass_mask(culling.auxiliary, culling.camera,
                                           draw.center, draw.half, draw.layers);
  // The reflection probe culls the set itself; a capture only a set the
  // camera culls.
  mask = static_cast<std::uint16_t>(mask & ~renderer::kPassReflectionProbe);
  if (cameraSees) {
    mask = static_cast<std::uint16_t>(mask & ~renderer::kPassCaptureMask);
  }
  if (!cameraSees || !draw.castShadows) {
    mask = static_cast<std::uint16_t>(mask & ~renderer::kPassShadowCaster);
  }
  if ((mask & renderer::kPassShadowCaster) != 0U) {
    mask = static_cast<std::uint16_t>(mask | renderer::kPassSetInstance);
  }
  return mask;
}

/// Whether `entity`'s scatter is drawn for the camera by its instance set.
bool scatter_in_set(const RenderPrepChunkJobData &jobData,
                    Entity entity) noexcept {
  return (jobData.auxiliary != nullptr) &&
         (jobData.auxiliary->instanceSets != nullptr) &&
         jobData.auxiliary->instanceSets->draws(entity);
}

/// The material a scatter's instances draw with: the one it references,
/// or the default material while it names none or that one is not loaded.
renderer::Material
scatter_material(const RenderPrepChunkJobData &jobData,
                 const MeshScatterComponent &scatter) noexcept {
  const renderer::Material *referenced =
      (scatter.materialAssetId != 0ULL)
          ? renderer::find_material_params(jobData.assetDatabase,
                                           scatter.materialAssetId)
          : nullptr;
  return (referenced != nullptr) ? *referenced : renderer::Material{};
}

/// Submits each of the first kMeshScatterCpuInstances instances of
/// `scatter` that a pass wants, one draw command each, culled by its own
/// bounds; the passes batch them into instanced draws. A scatter its GPU
/// instance set draws for the camera keeps only its other passes' draws.
/// Instances do not track motion, so a moving scatter carries no velocity.
void emit_scatter_draws(const RenderPrepChunkJobData &jobData,
                        renderer::CommandBufferBuilder &localBuffer,
                        Entity entity, const WorldTransform &transform,
                        const MeshScatterComponent &scatter,
                        const DrawCulling &culling) noexcept {
  const renderer::MeshHandle runtimeMesh =
      renderer::resolve_mesh_asset(jobData.assetDatabase, scatter.meshAssetId);
  const renderer::GpuMesh *mesh =
      (runtimeMesh != renderer::kInvalidMeshHandle)
          ? renderer::lookup_gpu_mesh(jobData.meshRegistry, runtimeMesh)
          : nullptr;
  if (mesh == nullptr) {
    return;
  }
  const math::Mat4 model = interpolated_world_matrix(
      *jobData.world, entity, transform, jobData.interpolationAlpha);
  renderer::DrawCommand command{};
  command.entity = entity.index;
  command.mesh = runtimeMesh;
  command.material = scatter_material(jobData, scatter);
  command.layers = scatter.layers;
  command.receiveShadows = scatter.receiveShadows;
  const std::uint32_t count = std::min(scatter.count, kMeshScatterCpuInstances);
  const bool inSet = scatter_in_set(jobData, entity);
  for (std::uint32_t i = 0U; i < count; ++i) {
    command.modelMatrix = math::mul(
        model, mesh_scatter_instance_matrix(mesh_scatter_instance(scatter, i)));
    DrawBounds draw{};
    math::transform_aabb(command.modelMatrix, mesh->boundsCenter,
                         mesh->boundsHalfExtents, &draw.center, &draw.half);
    draw.layers = scatter.layers;
    draw.castShadows = scatter.castShadows;
    command.passMask = inSet ? set_instance_pass_mask(culling, draw)
                             : draw_pass_mask(culling, draw);
    if (command.passMask == 0U) {
      continue;
    }
    command.sortKey.value = build_draw_sort_key(command.material, runtimeMesh,
                                                draw.center, jobData.view);
    submit_mesh_sections(jobData, localBuffer, command, *mesh, draw.center);
  }
}

void render_prep_chunk_job(void *userData) noexcept {
  auto *jobData = static_cast<RenderPrepChunkJobData *>(userData);
  if ((jobData == nullptr) || (jobData->world == nullptr) ||
      (jobData->localBuffers == nullptr) ||
      (jobData->assetDatabase == nullptr) ||
      (jobData->meshRegistry == nullptr)) {
    return;
  }

  const std::size_t threadIndex =
      static_cast<std::size_t>(core::current_thread_index());
  const std::size_t threadCount = jobData->threadCount;
  if (threadIndex >= threadCount) {
    mark_graph_failed(jobData->frameGraphFailed);
    return;
  }

  const Entity *entities = nullptr;
  const WorldTransform *transforms = nullptr;
  if (!jobData->world->read_world_transform_range(
          jobData->startIndex, jobData->count, &entities, &transforms)) {
    mark_graph_failed(jobData->frameGraphFailed);
    return;
  }

  renderer::CommandBufferBuilder &localBuffer =
      jobData->localBuffers[threadIndex];

  const RenderPrepView &view = jobData->view;
  DrawCulling culling{};
  culling.camera = math::frustum_from_view_projection(view.viewProjection,
                                                      jobData->depthZeroOne);
  culling.cullingMask = view.cullingMask;
  culling.overlayMask = view.overlayMask;
  prepare_auxiliary_culling(jobData->auxiliary, jobData->depthZeroOne,
                            &culling.auxiliary);

  for (std::size_t i = 0U; i < jobData->count; ++i) {
    const MeshComponent *meshComponent =
        jobData->world->get_mesh_component_ptr(entities[i]);
    if (meshComponent != nullptr) {
      emit_mesh_draw(*jobData, localBuffer, entities[i], transforms[i],
                     *meshComponent, culling);
    }

    const MeshScatterComponent *scatter =
        jobData->world->get_mesh_scatter_ptr(entities[i]);
    if (scatter != nullptr) {
      emit_scatter_draws(*jobData, localBuffer, entities[i], transforms[i],
                         *scatter, culling);
    }

    const FoliagePatchComponent *foliage =
        jobData->world->get_foliage_patch_component_ptr(entities[i]);
    if (foliage != nullptr) {
      emit_foliage_draws(*jobData, localBuffer, entities[i], transforms[i],
                         *foliage, culling);
    }
  }
}

void merge_command_buffers_job(void *userData) noexcept {
  auto *jobData = static_cast<MergeCommandsJobData *>(userData);
  if ((jobData == nullptr) || (jobData->merged == nullptr) ||
      (jobData->localBuffers == nullptr)) {
    return;
  }

  jobData->merged->reset();
  if (jobData->mergedAuxiliary != nullptr) {
    jobData->mergedAuxiliary->reset();
  }
  std::uint32_t dropped = 0U;
  for (std::size_t i = 0U; i < jobData->threadCount; ++i) {
    const renderer::CommandBufferView local = jobData->localBuffers[i].view();
    for (std::uint32_t c = 0U; c < local.count; ++c) {
      const renderer::DrawCommand &command = local.data[c];
      // Camera-visible commands feed the main list; the rest go to the
      // auxiliary list for the shadow and capture passes. Either
      // merged buffer has the capacity of one thread's buffer, so the sum
      // of the locals can exceed it; a command that does not fit is
      // dropped and counted, and the frame draws what did fit.
      renderer::CommandBufferBuilder *target =
          ((command.passMask & renderer::kPassCamera) != 0U)
              ? jobData->merged
              : jobData->mergedAuxiliary;
      if ((target == nullptr) || !target->submit(command)) {
        ++dropped;
      }
    }
  }
  if ((dropped > 0U) && (jobData->droppedDrawCommands != nullptr)) {
    jobData->droppedDrawCommands->fetch_add(dropped,
                                            std::memory_order_relaxed);
  }
  jobData->merged->sort_by_key();
  if (jobData->mergedAuxiliary != nullptr) {
    jobData->mergedAuxiliary->sort_by_key();
  }
}

bool link_dependency(core::JobHandle prerequisite,
                     core::JobHandle dependent) noexcept {
  if (!core::is_valid_handle(prerequisite) ||
      !core::is_valid_handle(dependent)) {
    return false;
  }

  return core::add_dependency(prerequisite, dependent);
}

} // namespace

RenderPrepView make_render_prep_view(const renderer::CameraState &camera,
                                     float aspect) noexcept {
  RenderPrepView view{};
  view.viewProjection =
      math::mul(renderer::camera_projection_matrix(camera, aspect),
                math::look_at(camera.position, camera.target, camera.up));
  view.eye = camera.position;
  const math::Vec3 forward =
      math::normalize(math::sub(camera.target, camera.position));
  if (math::length_sq(forward) > 0.0F) {
    view.forward = forward;
  }
  const renderer::CameraDepthRange depthRange =
      renderer::camera_depth_range(camera);
  view.nearPlane = depthRange.nearPlane;
  view.farPlane = depthRange.farPlane;
  view.cullingMask = camera.cullingMask;
  view.overlayMask = camera.overlayMask;
  return view;
}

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
    renderer::CommandBufferBuilder *mergedAuxiliaryBuffer,
    const RenderPrepAuxiliaryInputs *auxiliary) noexcept {
  if ((context == nullptr) || (world == nullptr) ||
      (mergedCommandBuffer == nullptr) || (assetDatabase == nullptr) ||
      (meshRegistry == nullptr) || (chunkSize == 0U) ||
      !core::is_valid_handle(renderPrepPhaseHandle) ||
      !core::is_valid_handle(renderPhaseHandle) ||
      (outMergeHandle == nullptr)) {
    return false;
  }

  *outMergeHandle = {};

  if ((frameThreadCount == 0U) ||
      (frameThreadCount > context->localCommandBuffers.size())) {
    return false;
  }

  for (std::size_t i = 0U; i < frameThreadCount; ++i) {
    context->localCommandBuffers[i].reset();
  }

  const std::size_t transformCount = world->transform_count();

  std::size_t renderPrepJobCursor = 0U;
  std::size_t renderPrepHandleCount = 0U;
  begin_motion_frame(context->motion, *world);
  RenderPrepChunkJobData shared{};
  shared.world = world;
  shared.threadCount = frameThreadCount;
  shared.localBuffers = context->localCommandBuffers.data();
  shared.assetDatabase = assetDatabase;
  shared.meshRegistry = meshRegistry;
  shared.frameGraphFailed = frameGraphFailed;
  shared.droppedDrawCommands = droppedDrawCommands;
  shared.view = view;
  // Read here, on the thread building the graph, and handed to every chunk:
  // the jobs run on workers and the render device is main-thread only.
  shared.depthZeroOne = renderer::device_depth_zero_one();
  shared.interpolationAlpha = interpolationAlpha;
  shared.auxiliary = (mergedAuxiliaryBuffer != nullptr) ? auxiliary : nullptr;
  shared.motion = &context->motion;

  for (std::size_t start = 0U; start < transformCount; start += chunkSize) {
    if ((renderPrepJobCursor >= context->renderPrepJobData.size()) ||
        (renderPrepHandleCount >= context->renderPrepJobHandles.size())) {
      return false;
    }

    const std::size_t count = ((start + chunkSize) > transformCount)
                                  ? (transformCount - start)
                                  : chunkSize;

    RenderPrepChunkJobData &prepData =
        context->renderPrepJobData[renderPrepJobCursor];
    prepData = shared;
    prepData.startIndex = start;
    prepData.count = count;

    core::Job renderPrepJob{};
    renderPrepJob.function = &render_prep_chunk_job;
    renderPrepJob.data = &prepData;
    const core::JobHandle prepHandle = core::submit(renderPrepJob);
    if (!core::is_valid_handle(prepHandle)) {
      return false;
    }

    if (!link_dependency(renderPrepPhaseHandle, prepHandle) ||
        !link_dependency(prepHandle, renderPhaseHandle)) {
      return false;
    }

    context->renderPrepJobHandles[renderPrepHandleCount] = prepHandle;
    ++renderPrepHandleCount;
    ++renderPrepJobCursor;
  }

  context->mergeCommandsJobData = merge_job_data(
      shared, mergedCommandBuffer,
      (auxiliary != nullptr) ? mergedAuxiliaryBuffer : nullptr);

  core::Job mergeJob{};
  mergeJob.function = &merge_command_buffers_job;
  mergeJob.data = &context->mergeCommandsJobData;
  const core::JobHandle mergeHandle = core::submit(mergeJob);
  if (!core::is_valid_handle(mergeHandle)) {
    return false;
  }

  if (!link_dependency(renderPhaseHandle, mergeHandle)) {
    return false;
  }

  *outMergeHandle = mergeHandle;
  return true;
}

RenderPrepAuxiliaryInputs derive_render_prep_auxiliary_inputs(
    const renderer::SceneLightData &lights,
    const renderer::ReflectionProbeRequest *probes, std::size_t probeCount,
    const renderer::SceneCaptureRequest *captures,
    std::size_t captureCount) noexcept {
  RenderPrepAuxiliaryInputs inputs{};
  if (lights.directionalLightCount > 0U) {
    const math::Vec3 &direction = lights.directionalLights[0].direction;
    const float length = math::length(direction);
    if (length > 1.0e-6F) {
      inputs.directionalShadow = true;
      inputs.lightDirection = math::mul(direction, 1.0F / length);
      inputs.sweepDistance = renderer::kShadowCasterSweepDistance;
    }
  }
  for (std::size_t i = 0U; i < lights.pointLightCount; ++i) {
    const renderer::PointLightData &light = lights.pointLights[i];
    if (light.castShadow &&
        (inputs.localCasterCount < inputs.localCasters.size())) {
      inputs.localCasters[inputs.localCasterCount++] = {light.position,
                                                        light.radius};
    }
  }
  for (std::size_t i = 0U; i < lights.spotLightCount; ++i) {
    const renderer::SpotLightData &light = lights.spotLights[i];
    if (light.castShadow &&
        (inputs.localCasterCount < inputs.localCasters.size())) {
      inputs.localCasters[inputs.localCasterCount++] = {light.position,
                                                        light.radius};
    }
  }
  for (std::size_t i = 0U;
       (i < probeCount) && (inputs.probeCount < inputs.probeSpheres.size());
       ++i) {
    inputs.probeMasks[inputs.probeCount] = probes[i].cullingMask;
    inputs.probeSpheres[inputs.probeCount++] = {
        probes[i].position, probes[i].captureDistance};
  }
  for (std::size_t i = 0U;
       (i < captureCount) &&
       (inputs.captureCount < inputs.captureViewProjections.size());
       ++i) {
    const renderer::SceneCaptureRequest &request = captures[i];
    const float aspect =
        (request.height > 0U)
            ? (static_cast<float>(request.width) /
               static_cast<float>(request.height))
            : 1.0F;
    inputs.captureMasks[inputs.captureCount] = request.camera.cullingMask;
    inputs.captureViewProjections[inputs.captureCount++] = math::mul(
        renderer::camera_projection_matrix(request.camera, aspect),
        math::look_at(request.camera.position, request.camera.target,
                      request.camera.up));
  }
  return inputs;
}

} // namespace engine::runtime

// Implements render prep pipeline behavior for the Engine runtime world.

#include "engine/runtime/render_prep_pipeline.h"

#include <atomic>
#include <cmath>
#include <cstddef>

#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/math/aabb.h"
#include "engine/math/frustum.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/math/vec4.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/shadow_map.h"

namespace engine::runtime {

namespace {

/// Whether a sphere overlaps the axis-aligned box.
bool aabb_intersects_sphere(const math::Vec3 &center, const math::Vec3 &half,
                            const math::Vec3 &spherePos,
                            float radius) noexcept {
  const float dx = std::fmax(std::fabs(spherePos.x - center.x) - half.x, 0.0F);
  const float dy = std::fmax(std::fabs(spherePos.y - center.y) - half.y, 0.0F);
  const float dz = std::fmax(std::fabs(spherePos.z - center.z) - half.z, 0.0F);
  return ((dx * dx) + (dy * dy) + (dz * dz)) <= (radius * radius);
}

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

/// Which auxiliary passes want a draw the camera culled: zero drops it.
std::uint16_t auxiliary_pass_mask(const AuxiliaryCulling &aux,
                                  const math::Frustum &cameraFrustum,
                                  const math::Vec3 &center,
                                  const math::Vec3 &half) noexcept {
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
      if (aabb_intersects_sphere(center, half, caster.position,
                                 caster.radius)) {
        mask |= renderer::kPassShadowCaster;
        break;
      }
    }
  }
  const std::size_t captureCount =
      (aux.inputs->captureCount < renderer::kMaxSceneCaptures)
          ? aux.inputs->captureCount
          : renderer::kMaxSceneCaptures;
  for (std::size_t i = 0U; i < captureCount; ++i) {
    if (!math::frustum_excludes_box(aux.captureFrusta[i], center, half)) {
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
    if (aabb_intersects_sphere(center, half, probe.position, probe.radius)) {
      mask |= renderer::kPassReflectionProbe;
      break;
    }
  }
  return mask;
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
      renderer::draw_key_shading_model_bits(material.shadingModel);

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
  const math::Mat4 &vp = view.viewProjection;
  const math::Frustum frustum =
      math::frustum_from_view_projection(vp, jobData->depthZeroOne);
  AuxiliaryCulling auxiliary{};
  prepare_auxiliary_culling(jobData->auxiliary, jobData->depthZeroOne,
                            &auxiliary);

  for (std::size_t i = 0U; i < jobData->count; ++i) {
    const MeshComponent *meshComponent =
        jobData->world->get_mesh_component_ptr(entities[i]);
    if (meshComponent != nullptr) {
      // Culled by the mesh's own bounds under the entity's transform:
      // what is drawn, not a unit cube or a collider that may be smaller
      // or offset. The handle is peeked first so a culled mesh does not
      // count as used this frame; a visible one is resolved below.
      const renderer::MeshHandle peekedMesh = renderer::peek_mesh_asset(
          jobData->assetDatabase, meshComponent->meshAssetId);
      const renderer::GpuMesh *peeked =
          (peekedMesh != renderer::kInvalidMeshHandle)
              ? renderer::lookup_gpu_mesh(jobData->meshRegistry, peekedMesh)
              : nullptr;
      math::Vec3 center = transforms[i].position;
      math::Vec3 half(0.0F, 0.0F, 0.0F);
      if (peeked != nullptr) {
        math::transform_aabb(transforms[i].matrix, peeked->boundsCenter,
                             peeked->boundsHalfExtents, &center, &half);
      }

      const std::uint16_t passMask =
          (peeked == nullptr) ? std::uint16_t{0U}
          : math::frustum_excludes_box(frustum, center, half)
              ? auxiliary_pass_mask(auxiliary, frustum, center, half)
              : renderer::kPassCamera;
      if (passMask != 0U) {
        const renderer::MeshHandle runtimeMesh = renderer::resolve_mesh_asset(
            jobData->assetDatabase, meshComponent->meshAssetId);
        if (runtimeMesh != renderer::kInvalidMeshHandle) {
          const renderer::GpuMesh *mesh =
              renderer::lookup_gpu_mesh(jobData->meshRegistry, runtimeMesh);
          if (mesh != nullptr) {
            renderer::DrawCommand command{};
            command.entity = entities[i].index;
            command.mesh = runtimeMesh;
            // Material asset reference wins; inline fields are the fallback
            // (also used when the referenced material is not resolvable).
            const renderer::Material *materialParams =
                (meshComponent->materialAssetId != 0ULL)
                    ? renderer::find_material_params(
                          jobData->assetDatabase,
                          meshComponent->materialAssetId)
                    : nullptr;
            if (materialParams != nullptr) {
              command.material = *materialParams;
            } else {
              command.material.albedo = meshComponent->albedo;
              command.material.roughness = meshComponent->roughness;
              command.material.metallic = meshComponent->metallic;
              command.material.opacity = meshComponent->opacity;
            }
            // A referenced scene capture overrides the albedo texture; the
            // handle is a stable read-only registration, so this is safe
            // from worker threads.
            if (meshComponent->sceneCaptureSourceId != 0U) {
              const Entity captureEntity =
                  jobData->world->find_entity_by_persistent_id(
                      meshComponent->sceneCaptureSourceId);
              const std::int32_t captureSlot =
                  jobData->world->scene_capture_slot_for_entity(captureEntity);
              if (captureSlot >= 0) {
                const renderer::TextureHandle captureTexture =
                    renderer::scene_capture_texture_handle(
                        static_cast<std::size_t>(captureSlot));
                if (captureTexture != renderer::kInvalidTextureHandle) {
                  command.material.albedoTexture = captureTexture;
                }
              }
            }
            command.modelMatrix = transforms[i].matrix;
            if (jobData->interpolationAlpha < 1.0F) {
              math::Vec3 previousPosition{};
              math::Quat previousRotation{};
              math::Vec3 previousScale{};
              if (jobData->world->get_previous_world_trs(
                      entities[i], &previousPosition, &previousRotation,
                      &previousScale)) {
                const float alpha = jobData->interpolationAlpha;
                const WorldTransform &current = transforms[i];
                command.modelMatrix = math::compose_trs(
                    math::add(previousPosition,
                              math::mul(math::sub(current.position,
                                                  previousPosition),
                                        alpha)),
                    math::slerp(previousRotation, current.rotation, alpha),
                    math::add(previousScale,
                              math::mul(math::sub(current.scale,
                                                  previousScale),
                                        alpha)));
              }
            }
            static_assert(renderer::kInvalidSkinPalette == kInvalidAnimSlot,
                          "paletteSlot passes through to DrawCommand "
                          "unchanged, so the two invalid sentinels must "
                          "stay numerically equal");
            const AnimationComponent *animation =
                jobData->world->get_animation_component_ptr(entities[i]);
            if (animation != nullptr) {
              command.skinPalette = animation->paletteSlot;
            }
            command.sortKey.value = build_draw_sort_key(
                command.material, runtimeMesh, center, view);
            command.passMask = passMask;

            // Counted and skipped: every later submit into a full buffer
            // fails the same way, so the count stays exact.
            static_cast<void>(submit_render_command(
                localBuffer, command, jobData->droppedDrawCommands));
          }
        }
      }
    }

    const FoliagePatchComponent *foliage =
        jobData->world->get_foliage_patch_component_ptr(entities[i]);
    if (foliage == nullptr) {
      continue;
    }

    std::uint32_t instanceCount = foliage->instanceCount;
    if (instanceCount >
        static_cast<std::uint32_t>(FoliagePatchComponent::kMaxInstances)) {
      instanceCount =
          static_cast<std::uint32_t>(FoliagePatchComponent::kMaxInstances);
    }

    for (std::uint32_t instanceIndex = 0U; instanceIndex < instanceCount;
         ++instanceIndex) {
      const FoliageInstance &instance = foliage->instances[instanceIndex];
      std::uint32_t lodIndex = instance.lodIndex;
      if (lodIndex >=
          static_cast<std::uint32_t>(FoliagePatchComponent::kMaxLods)) {
        lodIndex = 0U;
      }

      const content::AssetId meshAsset =
          fallback_foliage_mesh_asset(*foliage, lodIndex);
      if (meshAsset == content::kInvalidAssetId) {
        continue;
      }

      const renderer::MeshHandle runtimeMesh =
          renderer::resolve_mesh_asset(jobData->assetDatabase, meshAsset);
      if (runtimeMesh == renderer::kInvalidMeshHandle) {
        continue;
      }

      const renderer::GpuMesh *mesh =
          renderer::lookup_gpu_mesh(jobData->meshRegistry, runtimeMesh);
      if (mesh == nullptr) {
        continue;
      }

      const float safeScale = (instance.scale > 0.0F) ? instance.scale : 1.0F;
      const math::Mat4 instanceLocal =
          math::compose_trs(instance.offset, math::Quat(),
                            math::Vec3(safeScale, safeScale, safeScale));
      const math::Mat4 model = math::mul(transforms[i].matrix, instanceLocal);
      math::Vec3 center{};
      math::Vec3 half{};
      renderer::draw_world_bounds(model, mesh->boundsCenter,
                                  mesh->boundsHalfExtents,
                                  foliage->windStrength, &center, &half);
      const std::uint16_t passMask =
          math::frustum_excludes_box(frustum, center, half)
              ? auxiliary_pass_mask(auxiliary, frustum, center, half)
              : renderer::kPassCamera;
      if (passMask == 0U) {
        continue;
      }

      renderer::DrawCommand command{};
      command.entity = entities[i].index;
      command.mesh = runtimeMesh;
      command.passMask = passMask;
      command.material.albedo = foliage->albedo;
      command.material.roughness = foliage->roughness;
      command.material.metallic = foliage->metallic;
      command.material.opacity = foliage->opacity;
      command.modelMatrix = model;
      command.foliageWindStrength = foliage->windStrength;
      command.foliageWindFrequency = foliage->windFrequency;
      command.foliageWindPhase = instance.phase;
      command.foliageLodIndex = lodIndex;
      command.sortKey.value =
          build_draw_sort_key(command.material, runtimeMesh, center, view);

      static_cast<void>(submit_render_command(
          localBuffer, command, jobData->droppedDrawCommands));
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
  // Read here, on the thread building the graph, and handed to every chunk:
  // the jobs run on workers and the render device is main-thread only.
  const bool depthZeroOne = renderer::device_depth_zero_one();
  std::size_t renderPrepHandleCount = 0U;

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
    prepData.world = world;
    prepData.startIndex = start;
    prepData.count = count;
    prepData.threadCount = frameThreadCount;
    prepData.localBuffers = context->localCommandBuffers.data();
    prepData.assetDatabase = assetDatabase;
    prepData.meshRegistry = meshRegistry;
    prepData.frameGraphFailed = frameGraphFailed;
    prepData.droppedDrawCommands = droppedDrawCommands;
    prepData.view = view;
    prepData.depthZeroOne = depthZeroOne;
    prepData.interpolationAlpha = interpolationAlpha;
    prepData.auxiliary =
        (mergedAuxiliaryBuffer != nullptr) ? auxiliary : nullptr;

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

  context->mergeCommandsJobData.merged = mergedCommandBuffer;
  context->mergeCommandsJobData.mergedAuxiliary =
      (auxiliary != nullptr) ? mergedAuxiliaryBuffer : nullptr;
  context->mergeCommandsJobData.localBuffers =
      context->localCommandBuffers.data();
  context->mergeCommandsJobData.threadCount = frameThreadCount;
  context->mergeCommandsJobData.frameGraphFailed = frameGraphFailed;
  context->mergeCommandsJobData.droppedDrawCommands = droppedDrawCommands;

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
    inputs.captureViewProjections[inputs.captureCount++] = math::mul(
        renderer::camera_projection_matrix(request.camera, aspect),
        math::look_at(request.camera.position, request.camera.target,
                      request.camera.up));
  }
  return inputs;
}

} // namespace engine::runtime

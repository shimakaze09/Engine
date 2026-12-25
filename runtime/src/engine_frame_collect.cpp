// Implements per-frame scene data collection for the pipeline: light and
// scene-capture gathering for the renderer plus the mesh readiness and
// draw counters.

#include "engine_frame_collect.h"

#include "interpolated_transform.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "engine/core/logging.h"
#include "engine/math/mat4.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/runtime/light_pose.h"
#include "engine/runtime/world.h"

namespace engine {

using runtime::LightComponent;
using runtime::ReflectionProbeComponent;
using runtime::SceneCaptureComponent;

std::size_t count_mesh_components(const runtime::World &world) noexcept {
  std::size_t count = 0U;
  world.for_each<runtime::MeshComponent>(
      [&count](runtime::Entity, const runtime::MeshComponent &) noexcept {
        ++count;
      });
  return count;
}

std::size_t
count_ready_mesh_components(const runtime::World &world,
                            const renderer::AssetDatabase *assets) noexcept {
  if (assets == nullptr) {
    return 0U;
  }

  std::size_t count = 0U;
  world.for_each<runtime::MeshComponent>(
      [&count, assets](runtime::Entity,
                       const runtime::MeshComponent &mesh) noexcept {
        if (renderer::mesh_asset_state(assets, mesh.meshAssetId) ==
            content::AssetState::Ready) {
          ++count;
        }
      });
  return count;
}


MeshAssetStateCounts
count_mesh_asset_states(const renderer::AssetDatabase *assets) noexcept {
  MeshAssetStateCounts counts{};
  if (assets == nullptr) {
    return counts;
  }

  for (std::size_t i = 0U; i < assets->meshAssets.size(); ++i) {
    if (!assets->occupied[i]) {
      continue;
    }

    switch (assets->meshAssets[i].state) {
    case content::AssetState::Ready:
      ++counts.ready;
      break;
    case content::AssetState::Loading:
      ++counts.loading;
      break;
    case content::AssetState::Failed:
      ++counts.failed;
      break;
    case content::AssetState::Unloaded:
      break;
    }
  }

  return counts;
}

namespace {

/// The pose `entity`'s light, pointing along `direction`, shines from at
/// `alpha` of the way through the fixed step.
runtime::LightPose drawn_light_pose(const runtime::World &world,
                                    runtime::Entity entity,
                                    const math::Vec3 &direction,
                                    float alpha) noexcept {
  const runtime::WorldTransform *transform =
      world.get_world_transform_read_ptr(entity);
  if (transform == nullptr) {
    return runtime::light_world_pose(world, entity, direction);
  }
  return runtime::light_pose(
      runtime::interpolated_world_matrix(world, entity, *transform, alpha),
      transform->rotation, direction);
}

/// Appends the directional and point LightComponents, in storage order,
/// while the renderer's fixed arrays have room.
void collect_light_components(const runtime::World &world, float alpha,
                              renderer::SceneLightData &sceneLights) noexcept {
  const auto lightCount = world.component_count<LightComponent>();
  for (std::size_t li = 0U; li < lightCount; ++li) {
    const runtime::LightComponent *lc = world.light_at(li);
    if (lc == nullptr) {
      continue;
    }
    const runtime::LightPose pose = drawn_light_pose(
        world, world.light_entity_at(li), lc->direction, alpha);
    if ((lc->type == runtime::LightType::Directional) &&
        (sceneLights.directionalLightCount < renderer::kMaxDirectionalLights)) {
      auto &dl =
          sceneLights.directionalLights[sceneLights.directionalLightCount++];
      dl.direction = pose.direction;
      dl.color = lc->color;
      dl.intensity = lc->intensity;
      dl.layers = lc->cullingMask;
    } else if ((lc->type == runtime::LightType::Point) &&
               (sceneLights.pointLightCount < renderer::kMaxPointLights)) {
      auto &pl = sceneLights.pointLights[sceneLights.pointLightCount++];
      pl.position = pose.position;
      pl.color = lc->color;
      pl.intensity = lc->intensity;
      pl.layers = lc->cullingMask;
    }
  }
}

} // namespace

renderer::SceneLightData collect_scene_lights(const runtime::World &world,
                                              float alpha) noexcept {
  renderer::SceneLightData sceneLights{};
  collect_light_components(world, alpha, sceneLights);

  // The first lights in storage order fill the renderer's fixed arrays.
  world.for_each<runtime::PointLightComponent>(
      [&](runtime::Entity entity, const runtime::PointLightComponent &plc) {
        if (sceneLights.pointLightCount >= renderer::kMaxPointLights) {
          return;
        }
        auto &pl = sceneLights.pointLights[sceneLights.pointLightCount++];
        pl.position =
            drawn_light_pose(world, entity, math::Vec3(), alpha).position;
        pl.color = plc.color;
        pl.intensity = plc.intensity;
        pl.radius = plc.radius;
        pl.castShadow = plc.castShadow;
        pl.layers = plc.cullingMask;
      });
  world.for_each<runtime::SpotLightComponent>(
      [&](runtime::Entity entity, const runtime::SpotLightComponent &slc) {
        if (sceneLights.spotLightCount >= renderer::kMaxSpotLights) {
          return;
        }
        auto &sl = sceneLights.spotLights[sceneLights.spotLightCount++];
        const runtime::LightPose pose =
            drawn_light_pose(world, entity, slc.direction, alpha);
        sl.position = pose.position;
        sl.direction = pose.direction;
        sl.color = slc.color;
        sl.intensity = slc.intensity;
        sl.radius = slc.radius;
        sl.innerConeAngle = slc.innerConeAngle;
        sl.outerConeAngle = slc.outerConeAngle;
        sl.castShadow = slc.castShadow;
        sl.layers = slc.cullingMask;
      });

  return sceneLights;
}

// ---------------------------------------------------------------------------
// Reflection probe collection
// ---------------------------------------------------------------------------

namespace {

/// Squared distance from `point` to the box `[boxMin, boxMax]`; 0 inside.
float squared_distance_to_box(const math::Vec3 &point, const math::Vec3 &boxMin,
                              const math::Vec3 &boxMax) noexcept {
  const float dx =
      std::fmax(std::fmax(boxMin.x - point.x, point.x - boxMax.x), 0.0F);
  const float dy =
      std::fmax(std::fmax(boxMin.y - point.y, point.y - boxMax.y), 0.0F);
  const float dz =
      std::fmax(std::fmax(boxMin.z - point.z, point.z - boxMax.z), 0.0F);
  return (dx * dx) + (dy * dy) + (dz * dz);
}

/// The request for `entity`'s probe: its box centred on the entity's world
/// position, its capture and bake settings and its culling mask.
renderer::ReflectionProbeRequest
probe_request(const runtime::World &world, runtime::Entity entity,
              const runtime::ReflectionProbeComponent &probe) noexcept {
  const runtime::WorldTransform *wt =
      world.get_world_transform_read_ptr(entity);
  const math::Vec3 position =
      (wt != nullptr) ? wt->position : math::Vec3(0.0F, 0.0F, 0.0F);
  const math::Vec3 half(std::fabs(probe.boxExtents.x),
                        std::fabs(probe.boxExtents.y),
                        std::fabs(probe.boxExtents.z));
  renderer::ReflectionProbeRequest request{};
  request.id = world.persistent_id(entity);
  request.position = position;
  request.boxMin = math::sub(position, half);
  request.boxMax = math::add(position, half);
  request.captureDistance = probe.radius;
  request.intensity = probe.intensity;
  request.boxProjection = probe.boxProjection;
  request.faceSize = probe.prefilteredResolution;
  request.mipLevels = probe.mipLevels;
  request.irradianceFaceSize = probe.irradianceResolution;
  request.cullingMask = probe.cullingMask;
  return request;
}

} // namespace

// A probe's box is centred on its entity's world position, spans its
// boxExtents (half sizes) along the world axes whatever the entity's
// rotation, and its capture reaches `radius`. A moving probe stands at the
// fixed step's pose: each new place costs a bake, so it takes no blended ones.
std::size_t collect_reflection_probes(const runtime::World &world,
                                      const math::Vec3 &cameraPosition,
                                      renderer::ReflectionProbeRequest *out,
                                      std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return 0U;
  }
  constexpr std::size_t kMaxProbes =
      runtime::World::kMaxReflectionProbeComponents;
  std::array<renderer::ReflectionProbeRequest, kMaxProbes> candidates{};
  std::array<float, kMaxProbes> distances{};
  std::size_t candidateCount = 0U;
  const auto probeCount = world.component_count<ReflectionProbeComponent>();
  for (std::size_t i = 0U; (i < probeCount) && (candidateCount < kMaxProbes);
       ++i) {
    const runtime::ReflectionProbeComponent *probe =
        world.reflection_probe_at(i);
    if (probe == nullptr) {
      continue;
    }
    const renderer::ReflectionProbeRequest &request =
        candidates[candidateCount] =
            probe_request(world, world.reflection_probe_entity_at(i), *probe);
    distances[candidateCount] =
        squared_distance_to_box(cameraPosition, request.boxMin, request.boxMax);
    ++candidateCount;
  }

  // Keep the nearest `capacity`: drop the farthest (the later on a tie)
  // until they fit, then write the rest in dense order.
  std::array<bool, kMaxProbes> kept{};
  for (std::size_t i = 0U; i < candidateCount; ++i) {
    kept[i] = true;
  }
  for (std::size_t remaining = candidateCount; remaining > capacity;
       --remaining) {
    std::size_t farthest = kMaxProbes;
    for (std::size_t i = 0U; i < candidateCount; ++i) {
      if (kept[i] &&
          ((farthest == kMaxProbes) || (distances[i] >= distances[farthest]))) {
        farthest = i;
      }
    }
    kept[farthest] = false;
  }
  std::size_t written = 0U;
  for (std::size_t i = 0U; i < candidateCount; ++i) {
    if (kept[i]) {
      out[written++] = candidates[i];
    }
  }
  return written;
}

// ---------------------------------------------------------------------------
// Scene capture collection
// ---------------------------------------------------------------------------

namespace {

/// Puts `camera` where `entity` is drawn at `alpha` of the way through the
/// fixed step, looking along the entity's -Z axis with its +Y axis up; at the
/// origin for an entity without a world transform.
void aim_capture(const runtime::World &world, runtime::Entity entity,
                 float alpha, renderer::CameraState *camera) noexcept {
  const runtime::WorldTransform *transform =
      world.get_world_transform_read_ptr(entity);
  const math::Mat4 model =
      (transform != nullptr)
          ? runtime::interpolated_world_matrix(world, entity, *transform, alpha)
          : math::identity();
  const math::Quat rotation =
      (transform != nullptr) ? transform->rotation : math::Quat();
  const math::Vec4 &place = model.columns[3];
  camera->position = math::Vec3(place.x, place.y, place.z);
  camera->target = math::add(
      camera->position, math::normalize(math::turned_direction(
                            model, rotation, math::Vec3(0.0F, 0.0F, -1.0F))));
  camera->up = math::normalize(
      math::turned_direction(model, rotation, math::Vec3(0.0F, 1.0F, 0.0F)));
}

} // namespace

// Converts enabled SceneCaptureComponents (dense order) into renderer capture
// requests.
std::size_t collect_scene_captures(const runtime::World &world, float alpha,
                                   renderer::SceneCaptureRequest *outRequests,
                                   std::size_t capacity) noexcept {
  if (outRequests == nullptr) {
    return 0U;
  }

  std::size_t requestCount = 0U;
  const auto captureCount = world.component_count<SceneCaptureComponent>();
  for (std::size_t ci = 0U; (ci < captureCount) && (requestCount < capacity);
       ++ci) {
    const runtime::SceneCaptureComponent *capture = world.scene_capture_at(ci);
    if ((capture == nullptr) || !capture->enabled) {
      continue;
    }

    renderer::SceneCaptureRequest &request = outRequests[requestCount];
    request = renderer::SceneCaptureRequest{};
    aim_capture(world, world.scene_capture_entity_at(ci), alpha,
                &request.camera);
    request.camera.fovRadians = capture->fovRadians;
    request.camera.nearPlane = capture->nearPlane;
    request.camera.farPlane = capture->farPlane;
    request.camera.cullingMask = capture->cullingMask;
    request.width = capture->width;
    request.height = capture->height;
    ++requestCount;
  }

  return requestCount;
}

bool assets_loading(const renderer::AssetDatabase *database,
                    const renderer::AssetManager *manager,
                    const content::AssetStreamingQueue *queue) noexcept {
  return (count_mesh_asset_states(database).loading > 0U) ||
         (renderer::pending_asset_request_count(manager) > 0U) ||
         (content::pending_load_count(queue) > 0U);
}

void log_dropped_draws(std::uint32_t dropped) noexcept {
  // Sized for the text plus a full ten-digit count.
  char message[256] = {};
  std::snprintf(message, sizeof(message),
                "render prep dropped %u draws: more visible draws than a "
                "command buffer holds, the frame is drawn incomplete "
                "(reported once per run; EngineStats.droppedDrawCommands "
                "carries the per-frame count)",
                dropped);
  core::log_message(core::LogLevel::Warning, "render_prep", message);
}

void count_auxiliary_draws(const renderer::CommandBufferView &auxiliary,
                           core::EngineStats *stats) noexcept {
  std::uint32_t casters = 0U;
  std::uint32_t captureOnly = 0U;
  std::uint32_t probeDraws = 0U;
  for (std::uint32_t i = 0U; i < auxiliary.count; ++i) {
    const std::uint32_t mask = auxiliary.data[i].passMask;
    casters += ((mask & renderer::kPassShadowCaster) != 0U) ? 1U : 0U;
    captureOnly += ((mask & renderer::kPassCaptureMask) != 0U) ? 1U : 0U;
    probeDraws += ((mask & renderer::kPassReflectionProbe) != 0U) ? 1U : 0U;
  }
  stats->offscreenShadowCasters = casters;
  stats->captureOnlyDraws = captureOnly;
  stats->reflectionProbeDraws = probeDraws;
}

bool probe_bake_due(ProbeBakeWatch *watch, std::uint32_t contentEpoch,
                    bool assetsLoading) noexcept {
  const bool due =
      (watch->epochSeen && (contentEpoch != watch->contentEpoch)) ||
      (watch->assetsWereLoading && !assetsLoading);
  watch->contentEpoch = contentEpoch;
  watch->epochSeen = true;
  watch->assetsWereLoading = assetsLoading;
  return due;
}

} // namespace engine

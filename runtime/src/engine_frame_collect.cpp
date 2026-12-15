// Implements per-frame scene data collection for the pipeline: light and
// scene-capture gathering for the renderer plus the diagnostics counters.

#include "engine_frame_collect.h"

#include <array>
#include <cmath>
#include <cstddef>

#include "engine/math/quat.h"
#include "engine/math/vec3.h"
#include "engine/runtime/light_pose.h"
#include "engine/runtime/world.h"

namespace engine {

using runtime::LightComponent;
using runtime::ReflectionProbeComponent;
using runtime::SceneCaptureComponent;

bool vec3_has_motion(const math::Vec3 &value) noexcept {
  constexpr float kEpsilon = 0.0001F;
  return (value.x > kEpsilon) || (value.x < -kEpsilon) ||
         (value.y > kEpsilon) || (value.y < -kEpsilon) ||
         (value.z > kEpsilon) || (value.z < -kEpsilon);
}

std::size_t count_moving_rigid_bodies(const runtime::World &world) noexcept {
  std::size_t count = 0U;
  world.for_each<runtime::RigidBody>(
      [&count](runtime::Entity, const runtime::RigidBody &rigidBody) noexcept {
        if (vec3_has_motion(rigidBody.velocity) ||
            vec3_has_motion(rigidBody.acceleration)) {
          ++count;
        }
      });
  return count;
}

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

/// Appends the directional and point LightComponents, in storage order,
/// while the renderer's fixed arrays have room.
void collect_light_components(const runtime::World &world,
                              renderer::SceneLightData &sceneLights) noexcept {
  const auto lightCount = world.component_count<LightComponent>();
  for (std::size_t li = 0U; li < lightCount; ++li) {
    const runtime::LightComponent *lc = world.light_at(li);
    if (lc == nullptr) {
      continue;
    }
    const runtime::LightPose pose = runtime::light_world_pose(
        world, world.light_entity_at(li), lc->direction);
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

renderer::SceneLightData
collect_scene_lights(const runtime::World &world) noexcept {
  renderer::SceneLightData sceneLights{};
  collect_light_components(world, sceneLights);

  // The first lights in storage order fill the renderer's fixed arrays.
  world.for_each<runtime::PointLightComponent>(
      [&](runtime::Entity entity, const runtime::PointLightComponent &plc) {
        if (sceneLights.pointLightCount >= renderer::kMaxPointLights) {
          return;
        }
        auto &pl = sceneLights.pointLights[sceneLights.pointLightCount++];
        pl.position = runtime::light_world_pose(world, entity,
                                                math::Vec3(0.0F, 0.0F, 0.0F))
                          .position;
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
            runtime::light_world_pose(world, entity, slc.direction);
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
// rotation, and its capture reaches `radius`.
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

// Converts enabled SceneCaptureComponents (dense order) into renderer capture
// requests; the capture camera looks along the world rotation's -Z axis.
std::size_t collect_scene_captures(const runtime::World &world,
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

    const runtime::Entity captureEntity = world.scene_capture_entity_at(ci);
    const runtime::WorldTransform *wt =
        world.get_world_transform_read_ptr(captureEntity);
    const math::Vec3 position =
        (wt != nullptr) ? wt->position : math::Vec3(0.0F, 0.0F, 0.0F);
    const math::Quat rotation = (wt != nullptr) ? wt->rotation : math::Quat();

    renderer::SceneCaptureRequest &request = outRequests[requestCount];
    request = renderer::SceneCaptureRequest{};
    request.camera.position = position;
    request.camera.target = math::add(position, math::forward(rotation));
    request.camera.up = math::up(rotation);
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


} // namespace engine

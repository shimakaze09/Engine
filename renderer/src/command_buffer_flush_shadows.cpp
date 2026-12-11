// Implements the shadow-map passes: cached directional cascades, and the
// nearest-caster selection plus depth rendering for spot and point
// (cubemap) shadow lights.
#include "engine/renderer/command_buffer.h"

#include "command_buffer_capture.h"
#include "command_buffer_context.h"
#include "command_buffer_ibl.h"
#include "command_buffer_math.h"
#include "command_buffer_post_resources.h"
#include "command_buffer_sky.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "command_buffer_flush_internal.h"
#include "engine/core/cvar.h"
#include "engine/core/debug_draw.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/math/frustum.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/device_conventions.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/post_process_stack.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"
#include "shadow_caster_draw.h"

namespace engine::renderer {

bool shadow_caster_reaches(const math::Frustum &frustum, const GpuMesh &mesh,
                           const DrawCommand &command) noexcept {
  math::Vec3 center{};
  math::Vec3 half{};
  draw_world_bounds(command.modelMatrix, mesh.boundsCenter,
                    mesh.boundsHalfExtents, command.foliageWindStrength,
                    &center, &half);
  return !math::frustum_excludes_box(frustum, center, half);
}

math::Frustum shadow_caster_frustum(const math::Mat4 &viewProjection) noexcept {
  math::Frustum frustum = math::frustum_from_view_projection(
      viewProjection, device_depth_zero_one());
  // A plane no box falls behind.
  const math::Plane inert{math::Vec3(0.0F, 0.0F, 0.0F), 1.0F};
  for (const math::Plane &plane : frustum.planes) {
    const math::Vec3 &n = plane.normal;
    // A singular matrix (a light with no direction) bounds nothing, and
    // culling by it would drop casters at random: the pass draws them all.
    if (!(((n.x * n.x) + (n.y * n.y) + (n.z * n.z)) > 0.5F)) {
      for (math::Plane &each : frustum.planes) {
        each = inert;
      }
      return frustum;
    }
  }
  return frustum;
}

math::Frustum cascade_caster_frustum(const math::Mat4 &lightVP) noexcept {
  math::Frustum frustum = shadow_caster_frustum(lightVP);
  // The near plane (index 4) is made one no box falls behind.
  frustum.planes[4] = math::Plane{math::Vec3(0.0F, 0.0F, 0.0F), 1.0F};
  return frustum;
}

namespace {
// Nearest-caster selection entry: light index + squared camera distance.
struct ShadowCandidate final {
  std::size_t lightIndex = 0U;
  float distSq = 0.0F;
};

/// The shadow-casting lights among the first `count`, nearest the camera
/// first, ties broken on the light index so slot assignment is a function
/// of the scene, not of creation order. Returns how many there are.
template <typename Light, std::size_t N>
std::size_t nearest_shadow_lights(const std::array<Light, N> &lights,
                                  std::size_t count, const math::Vec3 &camPos,
                                  std::array<ShadowCandidate, N> *out) noexcept {
  std::size_t found = 0U;
  for (std::size_t li = 0U; li < count; ++li) {
    if (!lights[li].castShadow) {
      continue;
    }
    const math::Vec3 &p = lights[li].position;
    const float dx = p.x - camPos.x;
    const float dy = p.y - camPos.y;
    const float dz = p.z - camPos.z;
    (*out)[found++] = {li, dx * dx + dy * dy + dz * dz};
  }
  std::sort(out->data(), out->data() + found,
            [](const ShadowCandidate &a, const ShadowCandidate &b) noexcept {
              return (a.distSq < b.distSq) ||
                     ((a.distSq == b.distSq) && (a.lightIndex < b.lightIndex));
            });
  return found;
}


/// Operations the device has refused since it started, or 0 for a device
/// that does not count them.
std::uint64_t dropped_device_operations(const RenderDevice *dev) noexcept {
  return ((dev != nullptr) && (dev->debug_stats != nullptr))
             ? dev->debug_stats().droppedOperations
             : 0U;
}

} // namespace

void flush_shadow_passes(FrameFlushContext &ctx) noexcept {
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  const SceneLightData &lights = ctx.lights;
  const CommandBufferView &commandBufferView = ctx.commandBufferView;
  const GpuMeshRegistry *registry = ctx.registry;
  const std::size_t opaqueCount = ctx.opaqueCount;
  RendererFrameStats &frameStats = ctx.frameStats;
  const math::Mat4 &viewMat = ctx.viewMat;
  const math::Mat4 &projMat = ctx.projMat;
  const float nearP = ctx.nearP;
  const float farP = ctx.farP;
  const bool shadowEnabled = backend.shadowAvailable &&
                             backend.cvars.shadows.get_bool(true) &&
                             lights.directionalLightCount > 0U;

  CascadeSplits cascadeSplits{};
  bool directionalShadowCacheReused = false;
  if (shadowEnabled && ((opaqueCount + ctx.auxiliaryOpaqueCount) > 0U)) {
    const float lambda = backend.cvars.shadowLambda.get_float(0.75F);
    cascadeSplits = compute_cascade_splits(nearP, farP, lambda);

    const math::Vec3 &lightDir = lights.directionalLights[0].direction;
    std::array<math::Mat4, kShadowCascadeCount> lightMatrices{};

    for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
      const int shadowResolution = shadow_cascade_resolution(c);
      math::Mat4 lightVP = compute_cascade_matrix(
          viewMat, projMat, nearP, farP, lightDir,
          cascadeSplits.distances[c], cascadeSplits.distances[c + 1],
          shadowResolution);
      lightVP = snap_to_texel(lightVP, shadowResolution);

      backend.shadowState.cascades[c].lightViewProjection = lightVP;
      backend.shadowState.cascades[c].splitDistance =
          cascadeSplits.distances[c + 1];
      lightMatrices[c] = lightVP;
    }

    const std::uint64_t cacheKey = directional_shadow_cache_key(
        commandBufferView, opaqueCount, lights.directionalLights[0],
        cascadeSplits, lightMatrices, ctx.auxiliaryView,
        ctx.auxiliaryOpaqueCount, registry);
    // Skinned poses change every frame, so cached maps would freeze a
    // character's shadow mid-animation.
    const bool cacheEnabled = backend.cvars.shadowCache.get_bool(true) &&
                              (skin_palette_count() == 0U);
    // The cascade atlas is shared by the views: this view's cached maps
    // survive only while no other view has drawn its own cascades there.
    directionalShadowCacheReused =
        cacheEnabled && backend.view().directionalShadowCacheValid &&
        (backend.view().directionalShadowCacheKey == cacheKey) &&
        (backend.cascadeAtlasView == backend.currentView);

    if (directionalShadowCacheReused) {
      if (backend.cvars.shadowDebug.get_bool(false)) {
        core::log_message(core::LogLevel::Info, "renderer",
                          "reused directional shadow maps");
      }
    } else {
      gpu_profiler_begin_pass(GpuPassId::ShadowMap);
      const std::uint64_t droppedBefore = dropped_device_operations(dev);

      for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
        const math::Mat4 &lightVP = lightMatrices[c];
        const int shadowResolution = shadow_cascade_resolution(c);

        const ShadowAtlasTile tile = shadow_atlas_tile(c, shadowResolution);
        dev->bind_render_target(backend.shadowState.atlasTarget);
        dev->set_viewport(tile.x, tile.y, shadowResolution, shadowResolution);
        dev->apply_render_state(RenderState{DepthTest::Less, true,
                                            BlendMode::Disabled,
                                            CullMode::Back});
        dev->clear(ClearFlags::ColorDepth, 1.0F, 1.0F, 1.0F, 1.0F);

        dev->bind_program(backend.shadowDepthProgram);

        ShadowCasterPass pass{};
        pass.viewProjection = lightVP;
        pass.baseProgram = backend.shadowDepthProgram;
        const math::Frustum casterFrustum = cascade_caster_frustum(lightVP);
        for_each_shadow_caster(ctx, [&](const DrawCommand &command) noexcept {
          const GpuMesh *mesh = lookup_gpu_mesh(registry, command.mesh);
          if ((mesh == nullptr) ||
              (mesh->geometry == kInvalidDeviceGeometry) ||
              (mesh->vertexCount == 0U) ||
              !shadow_caster_reaches(casterFrustum, *mesh, command)) {
            return;
          }
          frameStats.triangleCount +=
              draw_shadow_caster(backend, dev, *mesh, command, pass);
          ++frameStats.drawCalls;
        });

        dev->bind_program(kInvalidDeviceProgram);
      }

      gpu_profiler_end_pass(GpuPassId::ShadowMap);
      // Kept unless the device dropped something from the pass or the
      // frame is one a swapchain reset applies to, whose off-screen output
      // has been seen not to land on Direct3D 12: such maps are drawn again
      // next frame rather than kept for as long as the scene is still.
      const bool landed = (dropped_device_operations(dev) == droppedBefore) &&
                          !device_frame_applies_reset(dev);
      backend.view().directionalShadowCacheKey = cacheKey;
      backend.view().directionalShadowCacheValid = landed;
      backend.cascadeAtlasView = backend.currentView;
    }
  } else {
    backend.view().directionalShadowCacheKey = 0U;
    backend.view().directionalShadowCacheValid = false;
  }

  const bool doSpotShadows =
      backend.spotShadowAvailable && backend.cvars.spotShadows.get_bool();
  if (doSpotShadows && (lights.spotLightCount > 0U)) {
    gpu_profiler_begin_pass(GpuPassId::SpotShadowMap);

    for (std::size_t i = 0U; i < kMaxSpotShadowLights; ++i) {
      backend.spotShadowState.slots[i].lightIndex = -1;
    }

    std::array<ShadowCandidate, kMaxSpotLights> spotCandidates{};
    const std::size_t spotCandidateCount = nearest_shadow_lights(
        lights.spotLights, lights.spotLightCount,
        ctx.backend.view().camera.position, &spotCandidates);
    if ((spotCandidateCount > kMaxSpotShadowLights) &&
        backend.cvars.shadowDebug.get_bool()) {
      core::log_message(core::LogLevel::Warning, "shadow",
                        "spot shadow casters dropped: only 4 slots available");
    }
    const std::size_t activeSpotShadows =
        std::min(spotCandidateCount, kMaxSpotShadowLights);
    for (std::size_t s = 0U; s < activeSpotShadows; ++s) {
      const std::size_t li = spotCandidates[s].lightIndex;
      auto &slot = backend.spotShadowState.slots[s];
      slot.lightIndex = static_cast<int>(li);
      slot.farPlane = lights.spotLights[li].radius;
      slot.lightViewProjection = compute_spot_shadow_matrix(
          lights.spotLights[li].position, lights.spotLights[li].direction,
          lights.spotLights[li].outerConeAngle, lights.spotLights[li].radius);
    }

    dev->bind_program(backend.shadowDepthProgram);
    for (std::size_t s = 0U; s < activeSpotShadows; ++s) {
      const auto &slot = backend.spotShadowState.slots[s];
      const ShadowAtlasTile tile =
          shadow_atlas_tile(s, kSpotShadowMapResolution);
      dev->bind_render_target(backend.spotShadowState.atlasTarget);
      dev->set_viewport(tile.x, tile.y, kSpotShadowMapResolution,
                        kSpotShadowMapResolution);
      dev->apply_render_state(RenderState{DepthTest::Less, true,
                                          BlendMode::Disabled,
                                          CullMode::Back});
      dev->clear(ClearFlags::ColorDepth, 1.0F, 1.0F, 1.0F, 1.0F);

      ShadowCasterPass pass{};
      pass.viewProjection = slot.lightViewProjection;
      pass.baseProgram = backend.shadowDepthProgram;
      const math::Frustum casterFrustum =
          shadow_caster_frustum(slot.lightViewProjection);
      for_each_shadow_caster(ctx, [&](const DrawCommand &cmd) noexcept {
        const GpuMesh *mesh = lookup_gpu_mesh(registry, cmd.mesh);
        if ((mesh == nullptr) || (mesh->geometry == kInvalidDeviceGeometry) ||
            !shadow_caster_reaches(casterFrustum, *mesh, cmd)) {
          return;
        }
        frameStats.triangleCount +=
            draw_shadow_caster(backend, dev, *mesh, cmd, pass);
        ++frameStats.drawCalls;
      });
    }

    dev->bind_program(kInvalidDeviceProgram);
    gpu_profiler_end_pass(GpuPassId::SpotShadowMap);
  }

  const bool doPointShadows =
      backend.pointShadowAvailable && backend.cvars.pointShadows.get_bool();
  for (std::size_t i = 0U; i < kMaxPointShadowLights; ++i) {
    backend.pointShadowState.slots[i].lightIndex = -1;
  }
  if (doPointShadows && (lights.pointLightCount > 0U)) {
    gpu_profiler_begin_pass(GpuPassId::PointShadowMap);

    std::array<ShadowCandidate, kMaxPointLights> pointCandidates{};
    const std::size_t pointCandidateCount = nearest_shadow_lights(
        lights.pointLights, lights.pointLightCount,
        ctx.backend.view().camera.position, &pointCandidates);
    if ((pointCandidateCount > kMaxPointShadowLights) &&
        backend.cvars.shadowDebug.get_bool()) {
      core::log_message(core::LogLevel::Warning, "shadow",
                        "point shadow casters dropped: only 4 slots available");
    }
    const std::size_t activePointShadows =
        std::min(pointCandidateCount, kMaxPointShadowLights);
    for (std::size_t s = 0U; s < activePointShadows; ++s) {
      const std::size_t li = pointCandidates[s].lightIndex;
      auto &slot = backend.pointShadowState.slots[s];
      slot.lightIndex = static_cast<int>(li);
      slot.farPlane = std::max(lights.pointLights[li].radius, 1.0F);
      compute_point_shadow_matrices(lights.pointLights[li].position,
                                    lights.pointLights[li].radius,
                                    slot.faceViewProjections);
    }

    dev->bind_program(backend.shadowDepthPointProgram);
    for (std::size_t s = 0U; s < activePointShadows; ++s) {
      const auto &slot = backend.pointShadowState.slots[s];
      const math::Vec3 &lightPos =
          lights.pointLights[static_cast<std::size_t>(slot.lightIndex)]
              .position;

      if (backend.shadowPointLightPosLoc.valid()) {
        dev->set_param_vec3(backend.shadowPointLightPosLoc, &lightPos.x);
      }
      if (backend.shadowPointFarPlaneLoc.valid()) {
        dev->set_param_f32(backend.shadowPointFarPlaneLoc, slot.farPlane);
      }

      for (int face = 0; face < 6; ++face) {
        dev->bind_render_target(slot.faceTargets[face]);
        dev->set_viewport(0, 0, kPointShadowMapResolution,
                          kPointShadowMapResolution);
        dev->apply_render_state(RenderState{DepthTest::Less, true,
                                            BlendMode::Disabled,
                                            CullMode::Back});
        dev->clear(ClearFlags::ColorDepth, 1.0F, 1.0F, 1.0F, 1.0F);

        ShadowCasterPass pass{};
        pass.viewProjection = slot.faceViewProjections[face];
        pass.point = true;
        pass.lightPosition = lightPos;
        pass.farPlane = slot.farPlane;
        pass.baseProgram = backend.shadowDepthPointProgram;
        const math::Frustum casterFrustum =
            shadow_caster_frustum(slot.faceViewProjections[face]);
        for_each_shadow_caster(ctx, [&](const DrawCommand &cmd) noexcept {
          const GpuMesh *mesh = lookup_gpu_mesh(registry, cmd.mesh);
          if ((mesh == nullptr) ||
              (mesh->geometry == kInvalidDeviceGeometry) ||
              !shadow_caster_reaches(casterFrustum, *mesh, cmd)) {
            return;
          }
          frameStats.triangleCount +=
              draw_shadow_caster(backend, dev, *mesh, cmd, pass);
          ++frameStats.drawCalls;
        });
      }
    }

    dev->bind_program(kInvalidDeviceProgram);
    gpu_profiler_end_pass(GpuPassId::PointShadowMap);
  }
  ctx.shadowEnabled = shadowEnabled;
  ctx.doSpotShadows = doSpotShadows;
  ctx.doPointShadows = doPointShadows;
}

} // namespace engine::renderer

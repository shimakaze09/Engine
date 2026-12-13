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

namespace {

/// Draws every caster that reaches `casterFrustum` into the bound shadow
/// target through `pass`, counting each draw in the frame's stats.
void draw_reaching_casters(FrameFlushContext &ctx,
                           const math::Frustum &casterFrustum,
                           const ShadowCasterPass &pass) noexcept {
  for_each_shadow_caster(ctx, [&](const DrawCommand &command) noexcept {
    const GpuMesh *mesh = lookup_gpu_mesh(ctx.registry, command.mesh);
    if ((mesh == nullptr) || (mesh->geometry == kInvalidDeviceGeometry) ||
        (mesh->vertexCount == 0U) ||
        !shadow_caster_reaches(casterFrustum, *mesh, command)) {
      return;
    }
    ctx.frameStats.triangleCount +=
        draw_shadow_caster(ctx.backend, ctx.dev, *mesh, command, pass);
    ++ctx.frameStats.drawCalls;
  });
}

/// Binds `target`, sets the viewport to the square of `side` pixels at
/// (x, y), and clears it to the far depth.
void begin_shadow_tile(const RenderDevice *dev, RenderTargetHandle target,
                       int x, int y, int side) noexcept {
  dev->bind_render_target(target);
  dev->set_viewport(x, y, side, side);
  dev->apply_render_state(
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
  dev->clear(ClearFlags::ColorDepth, 1.0F, 1.0F, 1.0F, 1.0F);
}

/// Places this view's four cascades for the first directional light into
/// the shadow state, which the lighting passes read, and returns their
/// matrices.
std::array<math::Mat4, kShadowCascadeCount>
place_cascades(FrameFlushContext &ctx) noexcept {
  BackendState &backend = ctx.backend;
  const float lambda = backend.cvars.shadowLambda.get_float(0.75F);
  const CascadeSplits splits = compute_cascade_splits(ctx.nearP, ctx.farP,
                                                      lambda);
  const math::Vec3 &lightDir = ctx.lights.directionalLights[0].direction;
  std::array<math::Mat4, kShadowCascadeCount> matrices{};
  for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
    const int resolution = shadow_cascade_resolution(c);
    matrices[c] = snap_to_texel(
        compute_cascade_matrix(ctx.viewMat, ctx.projMat, ctx.nearP, ctx.farP,
                               lightDir, splits.distances[c],
                               splits.distances[c + 1], resolution),
        resolution);
    backend.shadowState.cascades[c].lightViewProjection = matrices[c];
    backend.shadowState.cascades[c].splitDistance = splits.distances[c + 1];
  }
  return matrices;
}

/// Draws cascade `c` through `lightVP` into its tile of `atlas`; true when
/// the device kept every operation of the draw.
bool draw_cascade(FrameFlushContext &ctx, RenderTargetHandle atlas,
                  std::size_t c, const math::Mat4 &lightVP) noexcept {
  const RenderDevice *dev = ctx.dev;
  const std::uint64_t droppedBefore = dropped_device_operations(dev);
  const int resolution = shadow_cascade_resolution(c);
  const ShadowAtlasTile tile = shadow_atlas_tile(c, resolution);
  begin_shadow_tile(dev, atlas, tile.x, tile.y, resolution);
  dev->bind_program(ctx.backend.shadowDepthProgram);
  ShadowCasterPass pass{};
  pass.viewProjection = lightVP;
  pass.baseProgram = ctx.backend.shadowDepthProgram;
  draw_reaching_casters(ctx, cascade_caster_frustum(lightVP), pass);
  dev->bind_program(kInvalidDeviceProgram);
  return dropped_device_operations(dev) == droppedBefore;
}

/// Draws this view's directional cascades into its own atlas, each only
/// when its cached map would not redraw the same (CascadeCacheKeys).
/// Returns whether the lighting passes sample them.
bool flush_directional_shadows(FrameFlushContext &ctx) noexcept {
  BackendState &backend = ctx.backend;
  RenderViewResources &view = backend.view();
  if (!backend.shadowAvailable || !backend.cvars.shadows.get_bool(true) ||
      (ctx.lights.directionalLightCount == 0U) ||
      !ensure_cascade_atlas(backend.shadowState, backend.currentView)) {
    view.cascadeCacheValid.fill(false);
    return false;
  }
  if ((ctx.opaqueCount + ctx.auxiliaryOpaqueCount) == 0U) {
    view.cascadeCacheValid.fill(false);
    return true;
  }
  const std::array<math::Mat4, kShadowCascadeCount> matrices =
      place_cascades(ctx);
  const CascadeCacheKeys keys = directional_cascade_cache_keys(ctx, matrices);
  const bool cache = backend.cvars.shadowCache.get_bool(true);
  // A frame a swapchain reset applies to is drawn, never kept: its
  // off-screen output has been seen not to land on Direct3D 12.
  const bool keep = !device_frame_applies_reset(ctx.dev);
  const RenderTargetHandle atlas =
      backend.shadowState.atlases[backend.currentView].target;
  bool began = false;
  for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
    if (cache && !keys.animated[c] && view.cascadeCacheValid[c] &&
        (view.cascadeCacheKeys[c] == keys.keys[c])) {
      continue;
    }
    if (!began) {
      gpu_profiler_begin_pass(GpuPassId::ShadowMap);
      began = true;
    }
    // Kept unless the device dropped something from the draw: such a map
    // is drawn again next frame rather than kept while the scene is still.
    const bool landed = draw_cascade(ctx, atlas, c, matrices[c]);
    view.cascadeCacheKeys[c] = keys.keys[c];
    view.cascadeCacheValid[c] = landed && keep && !keys.animated[c];
  }
  if (began) {
    gpu_profiler_end_pass(GpuPassId::ShadowMap);
  } else if (backend.cvars.shadowDebug.get_bool(false)) {
    core::log_message(core::LogLevel::Info, "renderer",
                      "reused directional shadow maps");
  }
  return true;
}

/// Draws the spot shadow maps for the nearest shadow-casting spot lights
/// into the spot atlas; returns whether the lighting passes sample them.
bool flush_spot_shadows(FrameFlushContext &ctx) noexcept {
  BackendState &backend = ctx.backend;
  const SceneLightData &lights = ctx.lights;
  const bool doSpotShadows =
      backend.spotShadowAvailable && backend.cvars.spotShadows.get_bool();
  if (!doSpotShadows || (lights.spotLightCount == 0U)) {
    return doSpotShadows;
  }
  gpu_profiler_begin_pass(GpuPassId::SpotShadowMap);
  for (std::size_t i = 0U; i < kMaxSpotShadowLights; ++i) {
    backend.spotShadowState.slots[i].lightIndex = -1;
  }
  std::array<ShadowCandidate, kMaxSpotLights> candidates{};
  const std::size_t candidateCount = nearest_shadow_lights(
      lights.spotLights, lights.spotLightCount, backend.view().camera.position,
      &candidates);
  if ((candidateCount > kMaxSpotShadowLights) &&
      backend.cvars.shadowDebug.get_bool()) {
    core::log_message(core::LogLevel::Warning, "shadow",
                      "spot shadow casters dropped: only 4 slots available");
  }
  const std::size_t active = std::min(candidateCount, kMaxSpotShadowLights);
  for (std::size_t s = 0U; s < active; ++s) {
    const SpotLightData &light = lights.spotLights[candidates[s].lightIndex];
    auto &slot = backend.spotShadowState.slots[s];
    slot.lightIndex = static_cast<int>(candidates[s].lightIndex);
    slot.farPlane = light.radius;
    slot.lightViewProjection = compute_spot_shadow_matrix(
        light.position, light.direction, light.outerConeAngle, light.radius);
  }
  ctx.dev->bind_program(backend.shadowDepthProgram);
  for (std::size_t s = 0U; s < active; ++s) {
    const auto &slot = backend.spotShadowState.slots[s];
    const ShadowAtlasTile tile = shadow_atlas_tile(s, kSpotShadowMapResolution);
    begin_shadow_tile(ctx.dev, backend.spotShadowState.atlasTarget, tile.x,
                      tile.y, kSpotShadowMapResolution);
    ShadowCasterPass pass{};
    pass.viewProjection = slot.lightViewProjection;
    pass.baseProgram = backend.shadowDepthProgram;
    draw_reaching_casters(ctx, shadow_caster_frustum(slot.lightViewProjection),
                          pass);
  }
  ctx.dev->bind_program(kInvalidDeviceProgram);
  gpu_profiler_end_pass(GpuPassId::SpotShadowMap);
  return true;
}

/// Draws the six faces of `slot`'s point light, at `lightPos`.
void draw_point_slot(FrameFlushContext &ctx, const PointShadowData &slot,
                     const math::Vec3 &lightPos) noexcept {
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  if (backend.shadowPointLightPosLoc.valid()) {
    dev->set_param_vec3(backend.shadowPointLightPosLoc, &lightPos.x);
  }
  if (backend.shadowPointFarPlaneLoc.valid()) {
    dev->set_param_f32(backend.shadowPointFarPlaneLoc, slot.farPlane);
  }
  for (int face = 0; face < 6; ++face) {
    begin_shadow_tile(dev, slot.faceTargets[face], 0, 0,
                      kPointShadowMapResolution);
    ShadowCasterPass pass{};
    pass.viewProjection = slot.faceViewProjections[face];
    pass.point = true;
    pass.lightPosition = lightPos;
    pass.farPlane = slot.farPlane;
    pass.baseProgram = backend.shadowDepthPointProgram;
    draw_reaching_casters(
        ctx, shadow_caster_frustum(slot.faceViewProjections[face]), pass);
  }
}

/// Draws the cube maps for the nearest shadow-casting point lights;
/// returns whether the lighting passes sample them.
bool flush_point_shadows(FrameFlushContext &ctx) noexcept {
  BackendState &backend = ctx.backend;
  const SceneLightData &lights = ctx.lights;
  const bool doPointShadows =
      backend.pointShadowAvailable && backend.cvars.pointShadows.get_bool();
  for (std::size_t i = 0U; i < kMaxPointShadowLights; ++i) {
    backend.pointShadowState.slots[i].lightIndex = -1;
  }
  if (!doPointShadows || (lights.pointLightCount == 0U)) {
    return doPointShadows;
  }
  gpu_profiler_begin_pass(GpuPassId::PointShadowMap);
  std::array<ShadowCandidate, kMaxPointLights> candidates{};
  const std::size_t candidateCount = nearest_shadow_lights(
      lights.pointLights, lights.pointLightCount,
      backend.view().camera.position, &candidates);
  if ((candidateCount > kMaxPointShadowLights) &&
      backend.cvars.shadowDebug.get_bool()) {
    core::log_message(core::LogLevel::Warning, "shadow",
                      "point shadow casters dropped: only 4 slots available");
  }
  const std::size_t active = std::min(candidateCount, kMaxPointShadowLights);
  for (std::size_t s = 0U; s < active; ++s) {
    const PointLightData &light = lights.pointLights[candidates[s].lightIndex];
    auto &slot = backend.pointShadowState.slots[s];
    slot.lightIndex = static_cast<int>(candidates[s].lightIndex);
    slot.farPlane = std::max(light.radius, 1.0F);
    compute_point_shadow_matrices(light.position, light.radius,
                                  slot.faceViewProjections);
  }
  ctx.dev->bind_program(backend.shadowDepthPointProgram);
  for (std::size_t s = 0U; s < active; ++s) {
    const auto &slot = backend.pointShadowState.slots[s];
    draw_point_slot(
        ctx, slot,
        lights.pointLights[static_cast<std::size_t>(slot.lightIndex)].position);
  }
  ctx.dev->bind_program(kInvalidDeviceProgram);
  gpu_profiler_end_pass(GpuPassId::PointShadowMap);
  return true;
}

} // namespace

void flush_shadow_passes(FrameFlushContext &ctx) noexcept {
  ctx.shadowEnabled = flush_directional_shadows(ctx);
  ctx.doSpotShadows = flush_spot_shadows(ctx);
  ctx.doPointShadows = flush_point_shadows(ctx);
}

} // namespace engine::renderer

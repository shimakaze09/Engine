// Implements the shadow-map passes: each view's cached directional
// cascades, and the frame's spot and point (cubemap) maps, whose lights
// keep their slots while they stay among the nearest casters and whose
// maps any view reuses while a redraw would draw the same.
#include "engine/renderer/command_buffer.h"
#include "pass_target.h"
#include "target_formats.h"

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
#include "instance_set_pass.h"
#include "shadow_caster_draw.h"
#include "shadow_programs_state.h"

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

/// Draws every caster `reaches(mesh, command)` accepts into the bound
/// shadow target through `pass`, counting each draw in the frame's stats.
template <typename Reaches>
void draw_reaching_casters(FrameFlushContext &ctx, ShadowPrograms &programs,
                           const ShadowCasterPass &pass,
                           Reaches &&reaches) noexcept {
  for_each_shadow_caster(ctx, [&](const DrawCommand &command) noexcept {
    const GpuMesh *mesh = lookup_gpu_mesh(ctx.registry, command.mesh);
    if ((mesh == nullptr) || (mesh->geometry == kInvalidDeviceGeometry) ||
        (mesh->vertexCount == 0U) || !reaches(*mesh, command)) {
      return;
    }
    ctx.frameStats.triangleCount +=
        draw_shadow_caster(programs, ctx.dev, *mesh, command, pass);
    ++ctx.frameStats.drawCalls;
  });
}

/// Uploads the point light's position and far plane, which the point
/// depth program measures each fragment's distance against.
void upload_point_light(const RenderDevice *dev,
                        const PointShadowDepthProgram &point,
                        const math::Vec3 &position, float farPlane) noexcept {
  if (point.lightPosLoc.valid()) {
    dev->set_param_vec3(point.lightPosLoc, &position.x);
  }
  if (point.farPlaneLoc.valid()) {
    dev->set_param_f32(point.farPlaneLoc, farPlane);
  }
}

/// Binds `target`, sets the viewport to the square of `side` pixels at
/// (x, y), and clears it to the far depth.
void begin_shadow_tile(const RenderDevice *dev, RenderTargetHandle target,
                       int x, int y, int side) noexcept {
  // A tile starts from the far plane, and a point face's distance from
  // the farthest; the lighting samples both.
  constexpr PassAttachments kShadowTile{.colorLoad = LoadOp::Clear,
                                        .depthLoad = LoadOp::Clear,
                                        .clearColor = {1.0F, 1.0F, 1.0F, 1.0F},
                                        .formats = &kShadowDepthFormats};
  bind_pass_target(
      dev, target, {x, y, side, side}, kShadowTile,
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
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

/// Draws cascade `c`'s culled instance-set casters through the instance-list
/// depth program, each with one indirect draw.
void draw_cascade_sets(FrameFlushContext &ctx, const ShadowPrograms &programs,
                       const InstanceSetResources &sets, std::size_t c,
                       const math::Mat4 &lightVP) noexcept {
  const InstanceSetList *list = ctx.viewDesc->instanceSets;
  const RenderDevice *dev = ctx.dev;
  dev->bind_program(programs.instanced.program);
  dev->set_param_mat4(programs.instanced.lightMvpLoc, &lightVP.columns[0].x);
  for (std::size_t i = 0U; i < sets.storage->viewCount; ++i) {
    const InstanceCullDraw &draw = sets.storage->cascadeDraws[c][i];
    const GpuMesh *mesh = lookup_gpu_mesh(ctx.registry, list->sets[i].mesh);
    if ((draw.instanceCount != 0U) && (mesh != nullptr)) {
      draw_listed_instances(dev, mesh->geometry, draw, programs.instancedList);
      ++ctx.frameStats.drawCalls;
      ++ctx.frameStats.instanceSetShadowDraws;
    }
  }
  dev->bind_program(programs.depth.program);
}

/// Draws cascade `c` through `lightVP` into its tile of `atlas`, with the
/// instance sets `sets` culled for it when not null (their kPassSetInstance
/// draws then skipped); true when the device kept every operation of the
/// draw.
bool draw_cascade(FrameFlushContext &ctx, ShadowPrograms &programs,
                  RenderTargetHandle atlas, std::size_t c,
                  const math::Mat4 &lightVP,
                  const InstanceSetResources *sets) noexcept {
  const RenderDevice *dev = ctx.dev;
  const std::uint64_t droppedBefore = dropped_device_operations(dev);
  const int resolution = shadow_cascade_resolution(c);
  const ShadowAtlasTile tile = shadow_atlas_tile(c, resolution);
  begin_shadow_tile(dev, atlas, tile.x, tile.y, resolution);
  dev->bind_program(programs.depth.program);
  ShadowCasterPass pass{};
  pass.viewProjection = lightVP;
  pass.baseProgram = programs.depth.program;
  const math::Frustum frustum = cascade_caster_frustum(lightVP);
  const std::uint32_t mask = ctx.lights.directionalLights[0].layers;
  draw_reaching_casters(
      ctx, programs, pass,
      [&](const GpuMesh &mesh, const DrawCommand &command) {
        return caster_in_light_mask(command, mask) &&
               ((sets == nullptr) ||
                ((command.passMask & kPassSetInstance) == 0U)) &&
               shadow_caster_reaches(frustum, mesh, command);
      });
  if (sets != nullptr) {
    draw_cascade_sets(ctx, programs, *sets, c, lightVP);
  }
  dev->bind_program(kInvalidDeviceProgram);
  return dropped_device_operations(dev) == droppedBefore;
}

/// The instance sets that cast into this view's cascades, their culls
/// recorded for `matrices` before any tile binds; null when the instanced
/// depth program is unavailable or the view draws no sets, and then their
/// instances cast as draw commands.
const InstanceSetResources *casting_instance_sets(
    FrameFlushContext &ctx, const ShadowPrograms &programs,
    const InstanceSetResources *sets,
    const std::array<math::Mat4, kShadowCascadeCount> &matrices) noexcept {
  const bool cast =
      (programs.instanced.program != kInvalidDeviceProgram) &&
      (sets != nullptr) &&
      record_instance_set_cascades(
          ctx, *sets, ctx.lights.directionalLights[0].layers, matrices);
  return cast ? sets : nullptr;
}

/// Draws this view's directional cascades into its own atlas, each only
/// when its cached map would not redraw the same (CascadeCacheKeys).
/// Returns whether the lighting passes sample them.
bool flush_directional_shadows(FrameFlushContext &ctx, ShadowPrograms &programs,
                               const InstanceSetResources *drawnSets,
                               bool ready) noexcept {
  BackendState &backend = ctx.backend;
  RenderViewResources &view = backend.view();
  if (!ready || !backend.cvars.shadows.get_bool(true) ||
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
  const InstanceSetResources *sets =
      casting_instance_sets(ctx, programs, drawnSets, matrices);
  const CascadeCacheKeys keys = directional_cascade_cache_keys(
      ctx, matrices, (sets != nullptr) ? ctx.viewDesc->instanceSets : nullptr);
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
    const bool landed =
        draw_cascade(ctx, programs, atlas, c, matrices[c], sets);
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

/// The shadow-casting lights among the first `count`, at most `slots` of
/// them, nearest the camera first; logs, under r_shadow_debug, the casters
/// left without a slot. Returns how many it chose.
template <typename Light, std::size_t N>
std::size_t select_shadow_lights(const FrameFlushContext &ctx,
                                 const std::array<Light, N> &lights,
                                 std::size_t count, std::size_t slots,
                                 const char *dropped,
                                 std::array<ShadowCandidate, N> *out) noexcept {
  const std::size_t found = nearest_shadow_lights(
      lights, count, ctx.backend.view().camera.position, out);
  if ((found > slots) && ctx.backend.cvars.shadowDebug.get_bool()) {
    core::log_message(core::LogLevel::Warning, "shadow", dropped);
  }
  return std::min(found, slots);
}

/// Empties a slot: no light, and no map its cache vouches for.
void release_slot(SpotShadowData &slot) noexcept {
  slot.lightIndex = -1;
  slot.cache = ShadowMapCache{};
}

void release_slot(PointShadowData &slot) noexcept {
  slot.lightIndex = -1;
  for (ShadowMapCache &face : slot.faceCaches) {
    face = ShadowMapCache{};
  }
}

/// Gives the first `active` candidates the slots: one already in a slot
/// keeps it and the rest take the free slots, nearest first, so a light's
/// map stays where it was drawn while the light stays selected, whatever
/// order a view's camera puts the lights in. A light no longer selected
/// frees its slot.
template <typename Slot, std::size_t N, std::size_t M>
void assign_shadow_slots(Slot (&slots)[N],
                         const std::array<ShadowCandidate, M> &candidates,
                         std::size_t active) noexcept {
  std::array<bool, M> placed{};
  for (Slot &slot : slots) {
    bool kept = false;
    for (std::size_t c = 0U; (c < active) && !kept; ++c) {
      kept = static_cast<int>(candidates[c].lightIndex) == slot.lightIndex;
      placed[c] = placed[c] || kept;
    }
    if (!kept) {
      release_slot(slot);
    }
  }
  std::size_t open = 0U;
  for (std::size_t c = 0U; c < active; ++c) {
    while (!placed[c] && (slots[open].lightIndex != -1)) {
      ++open;
    }
    if (!placed[c]) {
      slots[open].lightIndex = static_cast<int>(candidates[c].lightIndex);
    }
  }
}

/// One local light's map: where it is drawn, through which pass, and the
/// volume its casters must reach.
struct LocalMap final {
  RenderTargetHandle target{};
  ShadowAtlasTile tile{};
  int resolution = 0;
  ShadowCasterPass pass{};
  LocalShadowVolume volume{};
};

/// The frame's local-map draws: the program bound and the profiler pass
/// opened by the first map drawn, closed by end_local_maps.
struct LocalMapBatch final {
  GpuPassId profilerPass = GpuPassId::SpotShadowMap;
  DeviceProgramHandle program = kInvalidDeviceProgram;
  bool began = false;
  /// Whether a map drawn now may be kept: never on a frame a swapchain
  /// reset applies to, whose off-screen output has been seen not to land
  /// on Direct3D 12.
  bool keep = true;
  /// The row's programs the maps' casters draw through.
  ShadowPrograms *programs = nullptr;
};

/// Opens the batch before its first map draws.
void begin_local_maps(const RenderDevice *dev, LocalMapBatch &batch) noexcept {
  if (!batch.began) {
    gpu_profiler_begin_pass(batch.profilerPass);
    dev->bind_program(batch.program);
    batch.began = true;
  }
}

void end_local_maps(const RenderDevice *dev,
                    const LocalMapBatch &batch) noexcept {
  if (batch.began) {
    dev->bind_program(kInvalidDeviceProgram);
    gpu_profiler_end_pass(batch.profilerPass);
  }
}

/// Whether `cache` vouches `map` already holds what drawing it now would
/// draw; `*key` receives the key of that draw.
bool local_map_cached(const FrameFlushContext &ctx, const LocalMap &map,
                      const ShadowMapCache &cache,
                      LocalShadowCacheKey *key) noexcept {
  *key = local_shadow_cache_key(ctx, map.pass, map.volume);
  return ctx.backend.cvars.shadowCache.get_bool(true) && !key->animated &&
         cache.valid && (cache.key == key->key);
}

/// Draws `map` in the open batch and records what `cache` now holds: kept
/// unless the device dropped part of the draw, the frame is not kept, or a
/// posed caster reaches the map.
void draw_local_map(FrameFlushContext &ctx, const LocalMapBatch &batch,
                    const LocalMap &map, const LocalShadowCacheKey &key,
                    ShadowMapCache &cache) noexcept {
  const std::uint64_t droppedBefore = dropped_device_operations(ctx.dev);
  begin_shadow_tile(ctx.dev, map.target, map.tile.x, map.tile.y,
                    map.resolution);
  draw_reaching_casters(ctx, *batch.programs, map.pass,
                        [&](const GpuMesh &mesh, const DrawCommand &command) {
                          return local_caster_reaches(map.volume, mesh,
                                                      command);
                        });
  cache.key = key.key;
  cache.valid = batch.keep && !key.animated &&
                (dropped_device_operations(ctx.dev) == droppedBefore);
}

/// Draws the spot maps of the nearest shadow-casting spot lights into the
/// spot atlas, each only when its cached tile would not redraw the same;
/// returns whether the lighting passes sample them.
bool flush_spot_shadows(FrameFlushContext &ctx, ShadowPrograms &programs,
                        bool ready) noexcept {
  BackendState &backend = ctx.backend;
  SpotShadowState &state = backend.spotShadowState;
  const SceneLightData &lights = ctx.lights;
  const bool doSpotShadows = ready && backend.cvars.spotShadows.get_bool();
  std::array<ShadowCandidate, kMaxSpotLights> candidates{};
  const std::size_t active =
      doSpotShadows ? select_shadow_lights(
                          ctx, lights.spotLights, lights.spotLightCount,
                          kMaxSpotShadowLights,
                          "spot shadow casters dropped: only 4 slots available",
                          &candidates)
                    : 0U;
  assign_shadow_slots(state.slots, candidates, active);
  LocalMapBatch batch{GpuPassId::SpotShadowMap, programs.depth.program, false,
                      !device_frame_applies_reset(ctx.dev), &programs};
  for (std::size_t s = 0U; s < kMaxSpotShadowLights; ++s) {
    SpotShadowData &slot = state.slots[s];
    if (slot.lightIndex < 0) {
      continue;
    }
    const SpotLightData &light =
        lights.spotLights[static_cast<std::size_t>(slot.lightIndex)];
    slot.farPlane = light.radius;
    slot.lightViewProjection = compute_spot_shadow_matrix(
        light.position, light.direction, light.outerConeAngle, light.radius);
    LocalMap map{state.atlasTarget,
                 shadow_atlas_tile(s, kSpotShadowMapResolution),
                 kSpotShadowMapResolution,
                 {},
                 {shadow_caster_frustum(slot.lightViewProjection),
                  {light.position, light.radius},
                  light.layers}};
    map.pass.viewProjection = slot.lightViewProjection;
    map.pass.baseProgram = programs.depth.program;
    LocalShadowCacheKey key{};
    if (!local_map_cached(ctx, map, slot.cache, &key)) {
      begin_local_maps(ctx.dev, batch);
      draw_local_map(ctx, batch, map, key, slot.cache);
    }
  }
  end_local_maps(ctx.dev, batch);
  return doSpotShadows;
}

/// Draws the faces of `slot`'s cube map, the point light `light`'s, that
/// their caches do not vouch for.
void refresh_point_slot(FrameFlushContext &ctx, LocalMapBatch &batch,
                        PointShadowData &slot,
                        const PointLightData &light) noexcept {
  LocalMap map{};
  map.resolution = kPointShadowMapResolution;
  map.pass.point = true;
  map.pass.lightPosition = light.position;
  map.pass.farPlane = slot.farPlane;
  map.pass.baseProgram = batch.programs->point.program;
  map.volume.range = {light.position, light.radius};
  map.volume.layers = light.layers;
  bool uploaded = false;
  for (std::size_t face = 0U; face < 6U; ++face) {
    map.target = slot.faceTargets[face];
    map.pass.viewProjection = slot.faceViewProjections[face];
    map.volume.frustum = shadow_caster_frustum(map.pass.viewProjection);
    LocalShadowCacheKey key{};
    if (local_map_cached(ctx, map, slot.faceCaches[face], &key)) {
      continue;
    }
    begin_local_maps(ctx.dev, batch);
    if (!uploaded) {
      upload_point_light(ctx.dev, batch.programs->point, light.position,
                         slot.farPlane);
      uploaded = true;
    }
    draw_local_map(ctx, batch, map, key, slot.faceCaches[face]);
  }
}

/// Draws the cube maps of the nearest shadow-casting point lights, each
/// face only when its cache does not vouch for it; returns whether the
/// lighting passes sample them.
bool flush_point_shadows(FrameFlushContext &ctx, ShadowPrograms &programs,
                         bool ready) noexcept {
  BackendState &backend = ctx.backend;
  PointShadowState &state = backend.pointShadowState;
  const SceneLightData &lights = ctx.lights;
  const bool doPointShadows = ready && backend.cvars.pointShadows.get_bool();
  std::array<ShadowCandidate, kMaxPointLights> candidates{};
  const std::size_t active =
      doPointShadows
          ? select_shadow_lights(
                ctx, lights.pointLights, lights.pointLightCount,
                kMaxPointShadowLights,
                "point shadow casters dropped: only 4 slots available",
                &candidates)
          : 0U;
  assign_shadow_slots(state.slots, candidates, active);
  LocalMapBatch batch{GpuPassId::PointShadowMap, programs.point.program, false,
                      !device_frame_applies_reset(ctx.dev), &programs};
  for (PointShadowData &slot : state.slots) {
    if (slot.lightIndex < 0) {
      continue;
    }
    const PointLightData &light =
        lights.pointLights[static_cast<std::size_t>(slot.lightIndex)];
    slot.farPlane = std::max(light.radius, 1.0F);
    compute_point_shadow_matrices(light.position, light.radius,
                                  slot.faceViewProjections);
    refresh_point_slot(ctx, batch, slot, light);
  }
  end_local_maps(ctx.dev, batch);
  return doPointShadows;
}

} // namespace

void flush_shadow_passes(FrameFlushContext &ctx, ShadowPrograms &programs,
                         const InstanceSetResources *sets) noexcept {
  // Palette contents are per frame, so no upload from an earlier run of
  // the row stands.
  programs.lastBonePalette = 0xFFFFFFFFU;
  programs.lastMaskedBonePalette = 0xFFFFFFFFU;
  const ShadowFamilies ready = shadow_families_ready(programs, ctx.backend);
  ctx.shadowEnabled =
      flush_directional_shadows(ctx, programs, sets, ready.directional);
  ctx.doSpotShadows = flush_spot_shadows(ctx, programs, ready.spot);
  ctx.doPointShadows = flush_point_shadows(ctx, programs, ready.point);
}

} // namespace engine::renderer

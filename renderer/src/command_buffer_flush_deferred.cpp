// Implements the deferred path: over the G-Buffer the G-buffer pass filled
// (gbuffer_pass.cpp) and the occlusion the SSAO pass left (ssao_pass.h),
// CPU tile light culling and per-light data-texture uploads, the G-Buffer
// debug or deferred lighting fullscreen pass, sky, and the forward
// transparent tail over the deferred depth.
#include "engine/renderer/command_buffer.h"
#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_capture.h"
#include "command_buffer_context.h"
#include "command_buffer_ibl.h"
#include "command_buffer_math.h"
#include "command_buffer_post_resources.h"
#include "command_buffer_sky.h"
#include "deferred_lighting_pass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "engine/core/cvar.h"
#include "engine/core/debug_draw.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"
#include "command_buffer_flush_internal.h"

namespace engine::renderer {

namespace {

/// The lighting's fullscreen draws write every pixel of the scene's colour
/// and keep the depth the G-buffer's was copied into.
constexpr PassAttachments kOverwriteScene =
    with_formats(kOverwriteColor, kSceneFormats);

/// R32F data texture (tile/per-light lookup tables): exact texel
/// fetches, so nearest filtering and edge clamping. Created empty and
/// cpu-updatable: creation with pixels would make it immutable and
/// every per-frame update_texture a silent no-op (bgfx discards
/// updates on mem-created textures).
DeviceTextureHandle create_r32f_data_texture(const RenderDevice *dev,
                                             std::int32_t width,
                                             std::int32_t height) noexcept {
  if ((dev == nullptr) || (dev->create_texture == nullptr)) {
    return kInvalidDeviceTexture;
  }
  TextureDesc desc{};
  desc.kind = TextureKind::Tex2D;
  desc.format = TextureFormat::R32F;
  desc.width = width;
  desc.height = height;
  desc.filter = TextureFilter::Nearest;
  desc.wrap = TextureWrap::ClampEdge;
  desc.pixelData = TexelData::F32;
  desc.cpuUpdatable = true;
  return dev->create_texture(desc);
}

/// Uploads the directional lights the deferred lighting shades: the
/// count always, so a scene that loses its suns stops shading them, then
/// each sun's direction and its colour with the intensity premultiplied.
/// The two w components carry the sun's culling mask, low and high 16
/// bits.
void upload_deferred_suns(const RenderDevice *dev,
                          const DeferredLightingProgram &light,
                          const SceneLightData &lights) noexcept {
  const std::size_t dirCount =
      std::min(lights.directionalLightCount, kMaxDirectionalLights);
  if (light.dirLightCountLoc.valid()) {
    dev->set_param_i32(light.dirLightCountLoc,
                       static_cast<std::int32_t>(dirCount));
  }
  if ((dirCount == 0U) || (dev->set_param_vec4_array == nullptr)) {
    return;
  }
  float direction[kMaxDirectionalLights * 4U] = {};
  float color[kMaxDirectionalLights * 4U] = {};
  for (std::size_t i = 0U; i < dirCount; ++i) {
    const auto &sun = lights.directionalLights[i];
    direction[(i * 4U) + 0U] = sun.direction.x;
    direction[(i * 4U) + 1U] = sun.direction.y;
    direction[(i * 4U) + 2U] = sun.direction.z;
    direction[(i * 4U) + 3U] = static_cast<float>(sun.layers & 0xFFFFU);
    color[(i * 4U) + 0U] = sun.color.x * sun.intensity;
    color[(i * 4U) + 1U] = sun.color.y * sun.intensity;
    color[(i * 4U) + 2U] = sun.color.z * sun.intensity;
    color[(i * 4U) + 3U] = static_cast<float>(sun.layers >> 16U);
  }
  if (light.dirLightDirLoc.valid()) {
    dev->set_param_vec4_array(light.dirLightDirLoc, direction,
                              static_cast<std::int32_t>(dirCount));
  }
  if (light.dirLightColorLoc.valid()) {
    dev->set_param_vec4_array(light.dirLightColorLoc, color,
                              static_cast<std::int32_t>(dirCount));
  }
}

/// Uploads the occlusion's unit, whether the SSAO pass left any
/// (ssao_pass.h), and the share of it direct light takes, held within 0 to
/// 1 so that no setting brightens an occluded surface or lights it
/// negatively.
void upload_deferred_occlusion(const FrameFlushContext &ctx,
                               const DeferredLightingProgram &light) noexcept {
  const RenderDevice *dev = ctx.dev;
  if (light.ssaoTextureLoc.valid()) {
    dev->set_param_i32(light.ssaoTextureLoc, 5);
  }
  if (light.ssaoEnabledLoc.valid()) {
    const bool enabled = ctx.ambientOcclusion != kInvalidDeviceTexture;
    dev->set_param_i32(light.ssaoEnabledLoc, enabled ? 1 : 0);
  }
  if (light.ssaoDirectLoc.valid()) {
    dev->set_param_f32(
        light.ssaoDirectLoc,
        std::clamp(ctx.backend.cvars.ssaoDirect.get_float(), 0.0F, 1.0F));
  }
}

/// What the lighting draw reads of this view's light table: the tile grid
/// and the table's row length in tiles. All zero when there is no table.
struct LightTableFrame final {
  int tileCountX = 0;
  int tileCountY = 0;
  int tilesPerRow = 0;
};

/// The largest texture side the light table may take: the device's, or
/// the lower r_tile_table_max_dimension. The cvar can only lower it: a
/// wrapped tile table is reachable natively only on a drawable wider than
/// any common display, so this is how that layout is exercised on one.
int light_table_limit(const FrameFlushContext &ctx) noexcept {
  const int limit = static_cast<int>(ctx.dev->caps.maxTextureDimension);
  const int lowered = ctx.backend.cvars.tileTableMaxDimension.get_int(0);
  return ((lowered > 0) && (lowered < limit)) ? lowered : limit;
}

/// Logs once that a view lights without its local lights, and why.
void warn_no_light_table(const char *reason, const FrameFlushContext &ctx,
                         int limit) noexcept {
  static bool warned = false;
  if (warned) {
    return;
  }
  char message[224] = {};
  std::snprintf(message, sizeof(message),
                "%s for a %dx%d drawable (texture limit %d); deferred "
                "lighting renders without local lights",
                reason, ctx.drawableWidth, ctx.drawableHeight, limit);
  core::log_message(core::LogLevel::Warning, "renderer", message);
  warned = true;
}

/// Releases the view's light table: without one the lighting reads no
/// local lights.
void drop_light_table(const RenderDevice *dev,
                      DeferredLightingViewTargets &targets) noexcept {
  if (targets.lightTable != kInvalidDeviceTexture) {
    dev->destroy_texture(targets.lightTable);
  }
  targets = DeferredLightingViewTargets{};
}

/// Fills `table` (layout.texelCount floats): the packed per-light rows at
/// the table's row stride, then the culled tile table. The tile table is
/// the flat tile array, which reinterprets exactly as rows of tilesPerRow
/// tiles, so nothing is repacked; a wrapped table's padded last row is
/// never addressed, it only has to exist for the upload.
bool fill_light_table(const FrameFlushContext &ctx,
                      DeferredLightingResources &pass,
                      const LightTableLayout &layout, float *table,
                      TileLightData &tiles) noexcept {
  if (!pack_light_data(ctx.lights, pass.lightDataBuffer,
                       kLightDataBufferSize)) {
    return false;
  }
  const auto stride = static_cast<std::size_t>(layout.width);
  const auto lightRow = static_cast<std::size_t>(kLightDataTexWidth);
  const auto lightRows = static_cast<std::size_t>(kLightTableTileRow);
  std::memset(table, 0, lightRows * stride * sizeof(float));
  for (std::size_t row = 0U; row < lightRows; ++row) {
    std::memcpy(table + (row * stride), pass.lightDataBuffer + (row * lightRow),
                lightRow * sizeof(float));
  }
  tiles.data = table + (lightRows * stride);
  tiles.dataSize = layout.texelCount - (lightRows * stride);
  return cull_lights_tiled(ctx.lights, &ctx.viewMat.columns[0].x,
                           &ctx.projMat.columns[0].x, device_depth_zero_one(),
                           ctx.drawableWidth, ctx.drawableHeight, tiles);
}

/// Lays out, fills and uploads this view's light table. A table that
/// cannot be laid out inside the texture limit, filled or created leaves
/// the view without one, which the lighting reads as no local lights.
LightTableFrame
upload_light_table(const FrameFlushContext &ctx,
                   DeferredLightingResources &pass,
                   DeferredLightingViewTargets &targets) noexcept {
  const RenderDevice *dev = ctx.dev;
  const int limit = light_table_limit(ctx);
  LightTableLayout layout{};
  if (!compute_light_table_layout(
          (ctx.drawableWidth + kTileSize - 1) / kTileSize,
          (ctx.drawableHeight + kTileSize - 1) / kTileSize, limit, layout)) {
    warn_no_light_table("the light table does not fit", ctx, limit);
    drop_light_table(dev, targets);
    return {};
  }
  // A failed grow leaves the buffer short instead of terminating the
  // process, and the size check below reads that as a failed fill.
  if (pass.tiles.size() < layout.texelCount) {
    static_cast<void>(pass.tiles.allocate(layout.texelCount));
  }
  TileLightData tiles{};
  if ((pass.tiles.size() < layout.texelCount) ||
      !fill_light_table(ctx, pass, layout, pass.tiles.data(), tiles)) {
    warn_no_light_table("light culling failed", ctx, limit);
    drop_light_table(dev, targets);
    return {};
  }
  if ((targets.lightTable != kInvalidDeviceTexture) &&
      ((layout.width != targets.lightTableWidth) ||
       (layout.height != targets.lightTableHeight))) {
    drop_light_table(dev, targets);
  }
  if (targets.lightTable == kInvalidDeviceTexture) {
    targets.lightTable =
        create_r32f_data_texture(dev, layout.width, layout.height);
    if (targets.lightTable == kInvalidDeviceTexture) {
      warn_no_light_table("light table creation failed", ctx, limit);
      return {};
    }
    targets.lightTableWidth = layout.width;
    targets.lightTableHeight = layout.height;
  }
  dev->update_texture(targets.lightTable, pass.tiles.data(), layout.width,
                      layout.height);
  return {tiles.tileCountX, tiles.tileCountY, layout.tiles.tilesPerRow};
}

} // namespace

bool seed_scene_depth(FrameFlushContext &ctx) noexcept {
  if (ctx.sceneDepthSeeded) {
    return true;
  }
  const BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  const PassResources &passRes = ctx.passRes;
  const TargetRect rect{0, 0, ctx.drawableWidth, ctx.drawableHeight};
  const RenderTargetHandle sceneTarget =
      pass_resource_target(passRes.sceneColor);
  if (backend.depthCopyProgram == kInvalidDeviceProgram) {
    return false;
  }
  // A fullscreen draw writes every pixel's depth from the G-buffer's
  // (DepthTest::Always), and the lit colour is kept (colorWrite off).
  constexpr PassAttachments kSeedDepth{.depthLoad = LoadOp::DontCare,
                                       .formats = &kSceneFormats};
  bind_pass_target(dev, sceneTarget, rect, kSeedDepth);
  RenderState seedState{DepthTest::Always, true, BlendMode::Disabled,
                        CullMode::None};
  seedState.colorWrite = false;
  dev->apply_render_state(seedState);
  dev->bind_program(backend.depthCopyProgram);
  dev->bind_texture_slot(0U, pass_resource_texture(passRes.gbufferDepth));
  if (backend.depthCopyDepthLoc.valid()) {
    dev->set_param_i32(backend.depthCopyDepthLoc, 0);
  }
  dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);
  dev->bind_texture_slot(0U, kInvalidDeviceTexture);
  dev->bind_program(kInvalidDeviceProgram);
  ctx.sceneDepthSeeded = true;
  return true;
}

void flush_deferred_path(FrameFlushContext &ctx,
                         DeferredLightingResources &pass,
                         DeferredLightingViewTargets &targets) noexcept {
  const DeferredLightingProgram &light = pass.lighting;
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  const SceneLightData &lights = ctx.lights;
  const PassResources &passRes = ctx.passRes;
  const int drawableWidth = ctx.drawableWidth;
  const int drawableHeight = ctx.drawableHeight;
  const DistanceFogSettings &fogSettings = ctx.fogSettings;
  const HeightFogSettings &heightFogSettings = ctx.heightFogSettings;
  const math::Mat4 &viewMat = ctx.viewMat;
  const math::Mat4 &projMat = ctx.projMat;
  const IblSelection &ibl = ctx.ibl;
  const int gbufferDebugMode = ctx.gbufferDebugMode;
  const bool shadowEnabled = ctx.shadowEnabled;
  const bool doSpotShadows = ctx.doSpotShadows;
  const bool doPointShadows = ctx.doPointShadows;
  RendererFrameStats &frameStats = ctx.frameStats;

  // The SSAO pass ran ahead of this one when it is on (ssao_pass.h).
  const bool ssaoEnabled = ctx.ambientOcclusion != kInvalidDeviceTexture;

  const LightTableFrame table = upload_light_table(ctx, pass, targets);

  if (gbufferDebugMode > 0 && pass.debug.program != kInvalidDeviceProgram) {
    gpu_profiler_begin_pass(GpuPassId::GBufferDebug);
    bind_pass_target(dev, pass_resource_target(passRes.sceneColor),
                     {0, 0, drawableWidth, drawableHeight}, kOverwriteScene,
                     RenderState{DepthTest::Disabled, true, BlendMode::Disabled,
                                 CullMode::Back});

    dev->bind_program(pass.debug.program);

    dev->bind_texture_slot(0U, pass_resource_texture(passRes.gbufferAlbedo));
    dev->bind_texture_slot(1U, pass_resource_texture(passRes.gbufferNormal));
    dev->bind_texture_slot(2U, pass_resource_texture(passRes.gbufferEmissive));
    dev->bind_texture_slot(3U, pass_resource_texture(passRes.gbufferDepth));

    if (pass.debug.albedoLoc.valid())
      dev->set_param_i32(pass.debug.albedoLoc, 0);
    if (pass.debug.normalLoc.valid())
      dev->set_param_i32(pass.debug.normalLoc, 1);
    if (pass.debug.emissiveLoc.valid())
      dev->set_param_i32(pass.debug.emissiveLoc, 2);
    if (pass.debug.depthLoc.valid())
      dev->set_param_i32(pass.debug.depthLoc, 3);
    // Debug mode:
    // 0=albedo,1=normals,2=metallic,3=roughness,4=emissive,5=AO,6=depth CVar
    // value 1..7 maps to shader 0..6.
    if (pass.debug.modeLoc.valid())
      dev->set_param_i32(pass.debug.modeLoc, gbufferDebugMode - 1);

    dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);

    dev->bind_texture_slot(0U, kInvalidDeviceTexture);
    dev->bind_texture_slot(1U, kInvalidDeviceTexture);
    dev->bind_texture_slot(2U, kInvalidDeviceTexture);
    dev->bind_texture_slot(3U, kInvalidDeviceTexture);
    dev->bind_program(kInvalidDeviceProgram);
    gpu_profiler_end_pass(GpuPassId::GBufferDebug);
    } else {
      gpu_profiler_begin_pass(GpuPassId::DeferredLighting);
      bind_pass_target(dev, pass_resource_target(passRes.sceneColor),
                       {0, 0, drawableWidth, drawableHeight}, kOverwriteScene,
                       RenderState{DepthTest::Disabled, true,
                                   BlendMode::Disabled, CullMode::Back});

      dev->bind_program(light.program);

      // Bind G-Buffer textures on slots 0-3, the light table on slot 4,
      // SSAO on slot 5, the G-buffer's render layers on 6 (the shadow
      // arrays and point cubes hold 7-12, IBL 13-15).
      dev->bind_texture_slot(0U, pass_resource_texture(passRes.gbufferAlbedo));
      dev->bind_texture_slot(1U, pass_resource_texture(passRes.gbufferNormal));
      dev->bind_texture_slot(2U,
                             pass_resource_texture(passRes.gbufferEmissive));
      dev->bind_texture_slot(3U, pass_resource_texture(passRes.gbufferDepth));
      dev->bind_texture_slot(4U, targets.lightTable);
      dev->bind_texture_slot(static_cast<std::uint32_t>(kDeferredLayersUnit),
                             pass_resource_texture(passRes.gbufferLayers));

      dev->bind_texture_slot(5U, ssaoEnabled ? ctx.ambientOcclusion
                                             : backend.fallbackTexture2D);

      if (light.gbufferAlbedoLoc.valid())
        dev->set_param_i32(light.gbufferAlbedoLoc, 0);
      if (light.gbufferNormalLoc.valid())
        dev->set_param_i32(light.gbufferNormalLoc, 1);
      if (light.gbufferEmissiveLoc.valid())
        dev->set_param_i32(light.gbufferEmissiveLoc, 2);
      if (light.gbufferDepthLoc.valid())
        dev->set_param_i32(light.gbufferDepthLoc, 3);
      if (light.lightTableLoc.valid())
        dev->set_param_i32(light.lightTableLoc, 4);
      if (light.gbufferLayersLoc.valid())
        dev->set_param_i32(light.gbufferLayersLoc, kDeferredLayersUnit);

      // Sampler units are assigned even when IBL is off: a samplerCube
      // uniform left at its default unit 0 aliases the sampler2D G-buffer
      // there, which is a draw-time GL_INVALID_OPERATION that corrupts
      // every deferred draw.
      if (light.irradianceMapLoc.valid()) {
        dev->set_param_i32(light.irradianceMapLoc, kIblIrradianceUnit);
      }
      if (light.prefilteredMapLoc.valid()) {
        dev->set_param_i32(light.prefilteredMapLoc, kIblPrefilteredUnit);
      }
      if (light.brdfLutLoc.valid()) {
        dev->set_param_i32(light.brdfLutLoc, kIblBrdfLutUnit);
      }
      const bool dlIblEnabled = ibl.available &&
                                (light.iblEnabledLoc.valid()) &&
                                (dev->bind_texture_slot != nullptr);
      if (light.iblEnabledLoc.valid()) {
        dev->set_param_i32(light.iblEnabledLoc, dlIblEnabled ? 1 : 0);
      }
      upload_probe_uniforms(dev, light.probeBoxMinLoc, light.probeBoxMaxLoc,
                            light.probeCenterLoc, ibl);
      if (dlIblEnabled) {
        dev->bind_texture_slot(kIblIrradianceUnit, ibl.irradiance);
        dev->bind_texture_slot(kIblPrefilteredUnit, ibl.prefiltered);
        dev->bind_texture_slot(kIblBrdfLutUnit, backend.brdfLutTexture);
        if (light.prefilteredMipsLoc.valid()) {
          dev->set_param_f32(light.prefilteredMipsLoc,
                             static_cast<float>(ibl.prefilteredMipLevels));
        }
      } else if (dev->bind_texture_slot != nullptr) {
        // Vulkan-family backends need valid descriptors on the declared
        // IBL samplers even with the ambient path constant.
        dev->bind_texture_slot(kIblIrradianceUnit, backend.fallbackCubemap);
        dev->bind_texture_slot(kIblPrefilteredUnit, backend.fallbackCubemap);
        dev->bind_texture_slot(kIblBrdfLutUnit, backend.fallbackTexture2D);
      }

      upload_deferred_occlusion(ctx, light);

      // Flat vocabulary: per-slot samplers, one mat4 array per
      // shadow kind, splits/indices/pos+far as packed vec4 payloads.
      {
        // Atlas samplers: one depth atlas for all of this view's
        // cascades. The disabled state still binds the 2-D fallback:
        // Vulkan-family backends need every declared sampler descriptor
        // valid at draw (same rule as the forward flush).
        dev->bind_texture_slot(
            static_cast<std::uint32_t>(kShadowCascadeAtlasUnit),
            shadowEnabled ? backend.cascade_atlas() : backend.fallbackTexture2D);
        if (light.shadowAtlasLoc.valid()) {
          dev->set_param_i32(light.shadowAtlasLoc, kShadowCascadeAtlasUnit);
        }
        float shadowMatrices[kShadowCascadeCount * 16U] = {};
        float cascadeSplits[4] = {};
        for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
          std::memcpy(&shadowMatrices[c * 16U],
                      &backend.shadowState.cascades[c]
                           .lightViewProjection.columns[0]
                           .x,
                      sizeof(float) * 16U);
          cascadeSplits[c] = backend.shadowState.cascades[c].splitDistance;
        }
        if (shadowEnabled) {
          if ((dev->set_param_mat4_array != nullptr) &&
              light.shadowMatrixParam.valid()) {
            dev->set_param_mat4_array(
                light.shadowMatrixParam, shadowMatrices,
                static_cast<std::int32_t>(kShadowCascadeCount));
          }
          if (light.cascadeSplitsParam.valid()) {
            dev->set_param_vec4(light.cascadeSplitsParam, cascadeSplits);
          }
        }
      }
      if (light.shadowEnabledLoc.valid()) {
        dev->set_param_i32(light.shadowEnabledLoc, shadowEnabled ? 1 : 0);
      }

      const bool spotShadowEnabled = doSpotShadows;
      dev->bind_texture_slot(static_cast<std::uint32_t>(kSpotShadowAtlasUnit),
                             spotShadowEnabled
                                 ? backend.spotShadowState.depthAtlasTexture
                                 : backend.fallbackTexture2D);
      if (light.spotShadowAtlasLoc.valid()) {
        dev->set_param_i32(light.spotShadowAtlasLoc, kSpotShadowAtlasUnit);
      }
      if (spotShadowEnabled) {
        float spotMatrices[kMaxSpotShadowLights * 16U] = {};
        float spotLightIdx[4] = {};
        for (std::size_t s = 0U; s < kMaxSpotShadowLights; ++s) {
          const auto &slot = backend.spotShadowState.slots[s];
          std::memcpy(&spotMatrices[s * 16U],
                      &slot.lightViewProjection.columns[0].x,
                      sizeof(float) * 16U);
          spotLightIdx[s] = static_cast<float>(slot.lightIndex);
        }
        if ((dev->set_param_mat4_array != nullptr) &&
            light.spotShadowMatrixParam.valid()) {
          dev->set_param_mat4_array(
              light.spotShadowMatrixParam, spotMatrices,
              static_cast<std::int32_t>(kMaxSpotShadowLights));
        }
        if (light.spotShadowLightIdxParam.valid()) {
          dev->set_param_vec4(light.spotShadowLightIdxParam, spotLightIdx);
        }
      }
      if (light.spotShadowEnabledLoc.valid()) {
        dev->set_param_i32(light.spotShadowEnabledLoc,
                           spotShadowEnabled ? 1 : 0);
      }

      // Bind point shadow cubemaps on their unit-map slots. The
      // samplerCube uniforms must point at their units even when point
      // shadows are off: left at the default unit 0 they alias the
      // sampler2D G-buffer binding, which makes the whole draw
      // GL_INVALID_OPERATION on conformant drivers.
      const bool pointShadowEnabled = doPointShadows;
      for (std::size_t s = 0U; s < kMaxPointShadowLights; ++s) {
        if (light.pointShadowMapLocs[s].valid()) {
          dev->set_param_i32(light.pointShadowMapLocs[s],
                             kPointShadowUnitBase +
                                 static_cast<std::int32_t>(s));
        }
      }
      if (pointShadowEnabled) {
        float pointPosFar[kMaxPointShadowLights * 4U] = {};
        float pointLightIdx[4] = {};
        for (std::size_t s = 0U; s < kMaxPointShadowLights; ++s) {
          const auto &slot = backend.pointShadowState.slots[s];
          const auto texUnit =
              static_cast<std::uint32_t>(kPointShadowUnitBase) +
              static_cast<std::uint32_t>(s);
          if (dev->bind_texture_slot != nullptr) {
            dev->bind_texture_slot(texUnit, slot.depthCubemap);
          }
          const math::Vec3 lp =
              point_shadow_slot_light_position(slot.lightIndex, lights);
          pointPosFar[s * 4U + 0U] = lp.x;
          pointPosFar[s * 4U + 1U] = lp.y;
          pointPosFar[s * 4U + 2U] = lp.z;
          pointPosFar[s * 4U + 3U] = slot.farPlane;
          pointLightIdx[s] = static_cast<float>(slot.lightIndex);
        }
        if ((dev->set_param_vec4_array != nullptr) &&
            light.pointShadowPosFarParam.valid()) {
          dev->set_param_vec4_array(
              light.pointShadowPosFarParam, pointPosFar,
              static_cast<std::int32_t>(kMaxPointShadowLights));
        }
        if (light.pointShadowLightIdxParam.valid()) {
          dev->set_param_vec4(light.pointShadowLightIdxParam, pointLightIdx);
        }
      }
      if (light.pointShadowEnabledLoc.valid()) {
        dev->set_param_i32(light.pointShadowEnabledLoc,
                           pointShadowEnabled ? 1 : 0);
      }

      if (light.tileCountXLoc.valid())
        dev->set_param_i32(light.tileCountXLoc, table.tileCountX);
      if (light.tileCountYLoc.valid())
        dev->set_param_i32(light.tileCountYLoc, table.tileCountY);
      if (light.tileTableRowTilesLoc.valid())
        dev->set_param_i32(light.tileTableRowTilesLoc, table.tilesPerRow);

      math::Mat4 invProj{};
      if (math::inverse(projMat, &invProj)) {
        if (light.invProjectionLoc.valid())
          dev->set_param_mat4(light.invProjectionLoc, &invProj.columns[0].x);
      }
      math::Mat4 invView{};
      if (math::inverse(viewMat, &invView)) {
        if (light.invViewLoc.valid())
          dev->set_param_mat4(light.invViewLoc, &invView.columns[0].x);
      }

      // Every directional light the forward program shades, so the two
      // paths light a surface alike. The shader shades each at unit
      // intensity, so the authored intensity premultiplies into the
      // colour here (the forward path multiplies it in the shader from a
      // packed colour+intensity array). The count always uploads, so a
      // scene that loses its suns stops shading them.
      upload_deferred_suns(dev, light, lights);

      if (light.cameraPosLoc.valid()) {
        dev->set_param_vec3(light.cameraPosLoc,
                            &ctx.backend.view().camera.position.x);
      }
      if (light.cameraForwardOrthoLoc.valid()) {
        // xyz = normalized view direction, w = 1 when orthographic:
        // the shader switches its view vector to the constant camera
        // forward under ortho — parallel rays have no per-pixel eye vector.
        const CameraState &activeCam = ctx.backend.view().camera;
        const math::Vec3 fwd = math::normalize(
            math::sub(activeCam.target, activeCam.position));
        const float forwardOrtho[4] = {
            fwd.x, fwd.y, fwd.z,
            math::projection_is_orthographic(activeCam.projection) ? 1.0F
                                                                   : 0.0F};
        dev->set_param_vec4(light.cameraForwardOrthoLoc, forwardOrtho);
      }
      if (light.screenSizeLoc.valid()) {
        const float screenSize[2] = {static_cast<float>(drawableWidth),
                                     static_cast<float>(drawableHeight)};
        dev->set_param_vec2(light.screenSizeLoc, screenSize);
      }
      upload_deferred_distance_fog_uniforms(light, dev, fogSettings);
      upload_deferred_height_fog_uniforms(light, dev, heightFogSettings);

      const auto plCount = static_cast<int>(std::min(
          lights.pointLightCount, static_cast<std::size_t>(kMaxPointLights)));
      if (light.pointLightCountLoc.valid())
        dev->set_param_i32(light.pointLightCountLoc, plCount);
      const auto slCount = static_cast<int>(std::min(
          lights.spotLightCount, static_cast<std::size_t>(kMaxSpotLights)));
      if (light.spotLightCountLoc.valid())
        dev->set_param_i32(light.spotLightCountLoc, slCount);

      dev->draw(backend.emptyGeometry, PrimitiveTopology::Triangles, 0, 3);

      for (std::uint32_t slot = 0U; slot <= 4U; ++slot) {
        dev->bind_texture_slot(slot, kInvalidDeviceTexture);
      }
      dev->bind_texture_slot(static_cast<std::uint32_t>(kDeferredLayersUnit),
                             kInvalidDeviceTexture);
      if (dlIblEnabled) {
        dev->bind_texture_slot(kIblIrradianceUnit, kInvalidDeviceTexture);
        dev->bind_texture_slot(kIblPrefilteredUnit, kInvalidDeviceTexture);
        dev->bind_texture_slot(kIblBrdfLutUnit, kInvalidDeviceTexture);
      }
      if (ssaoEnabled) {
        dev->bind_texture_slot(5U, kInvalidDeviceTexture);
      }
      dev->bind_texture_slot(
          static_cast<std::uint32_t>(kShadowCascadeAtlasUnit),
          kInvalidDeviceTexture);
      dev->bind_texture_slot(static_cast<std::uint32_t>(kSpotShadowAtlasUnit),
                             kInvalidDeviceTexture);
      dev->bind_program(kInvalidDeviceProgram);
      gpu_profiler_end_pass(GpuPassId::DeferredLighting);
    }

    frameStats.gpuGBufferMs = gpu_profiler_pass_ms(GpuPassId::GBuffer);
    frameStats.gpuDeferredLightMs =
        gpu_profiler_pass_ms(GpuPassId::DeferredLighting);
    frameStats.gpuSsaoMs = gpu_profiler_pass_ms(GpuPassId::SSAO);
}

} // namespace engine::renderer

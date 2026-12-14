// Implements the deferred lighting pass's setup, reload and release
// declared in deferred_lighting_pass.h, kept apart from its flush so a
// suite that draws the pass links without the shader system.

#include "deferred_lighting_pass.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"
#include "engine/renderer/light_culling.h"

#include <cstdio>
#include <initializer_list>
#include <new>

namespace engine::renderer {

namespace {

/// The G-buffer, tile, light and camera parameters; false when a required
/// one is missing (deferred_lighting_state.h says which).
bool resolve_scene_params(DeferredLightingProgram &program,
                          const RenderDevice *dev,
                          DeviceProgramHandle p) noexcept {
  bool ok = true;
  program.gbufferAlbedoLoc = required_param(&ok, dev, p, "uGBufferAlbedo");
  program.gbufferNormalLoc = required_param(&ok, dev, p, "uGBufferNormal");
  program.gbufferEmissiveLoc = required_param(&ok, dev, p, "uGBufferEmissive");
  program.gbufferDepthLoc = required_param(&ok, dev, p, "uGBufferDepth");
  program.tileLightTexLoc = required_param(&ok, dev, p, "uTileLightTex");
  program.tileCountXLoc = required_param(&ok, dev, p, "uTileCountX");
  program.tileCountYLoc = dev->shader_param(p, "uTileCountY");
  // Required: the shader divides the flat tile index by it to find the
  // table row, so a binding that never resolved would address every tile
  // past the first row wrongly rather than fail visibly.
  program.tileTableRowTilesLoc =
      required_param(&ok, dev, p, "uTileTableRowTiles");
  program.invProjectionLoc = required_param(&ok, dev, p, "uInvProjection");
  program.invViewLoc = required_param(&ok, dev, p, "uInvView");
  program.dirLightCountLoc = required_param(&ok, dev, p, "uDirLightCount");
  program.dirLightDirLoc = required_param(&ok, dev, p, "uDirLightDirection");
  program.dirLightColorLoc = required_param(&ok, dev, p, "uDirLightColor");
  program.cameraPosLoc = required_param(&ok, dev, p, "uCameraPos");
  program.cameraForwardOrthoLoc = dev->shader_param(p, "uCameraForwardOrtho");
  program.screenSizeLoc = dev->shader_param(p, "uScreenSize");
  program.pointLightCountLoc = required_param(&ok, dev, p, "uPointLightCount");
  program.spotLightCountLoc = required_param(&ok, dev, p, "uSpotLightCount");
  program.lightDataTexLoc = required_param(&ok, dev, p, "uLightDataTex");
  return ok;
}

/// The fog, image-based lighting, probe and SSAO parameters, all optional.
void resolve_surface_params(DeferredLightingProgram &program,
                            const RenderDevice *dev,
                            DeviceProgramHandle p) noexcept {
  program.fogModeLoc = dev->shader_param(p, "uFogMode");
  program.fogStartLoc = dev->shader_param(p, "uFogStart");
  program.fogEndLoc = dev->shader_param(p, "uFogEnd");
  program.fogDensityLoc = dev->shader_param(p, "uFogDensity");
  program.fogColorLoc = dev->shader_param(p, "uFogColor");
  program.heightFogEnabledLoc = dev->shader_param(p, "uHeightFogEnabled");
  program.heightFogBaseHeightLoc = dev->shader_param(p, "uHeightFogBaseHeight");
  program.heightFogDensityLoc = dev->shader_param(p, "uHeightFogDensity");
  program.heightFogFalloffLoc = dev->shader_param(p, "uHeightFogFalloff");
  program.heightFogStepCountLoc = dev->shader_param(p, "uHeightFogStepCount");
  program.iblEnabledLoc = dev->shader_param(p, "uIblEnabled");
  program.irradianceMapLoc = dev->shader_param(p, "uIrradianceMap");
  program.prefilteredMapLoc = dev->shader_param(p, "uPrefilteredMap");
  program.brdfLutLoc = dev->shader_param(p, "uBrdfLut");
  program.prefilteredMipsLoc = dev->shader_param(p, "uPrefilteredMips");
  program.probeBoxMinLoc = dev->shader_param(p, "uProbeBoxMin");
  program.probeBoxMaxLoc = dev->shader_param(p, "uProbeBoxMax");
  program.probeCenterLoc = dev->shader_param(p, "uProbeCenter");
  program.ssaoTextureLoc = dev->shader_param(p, "uSsaoTexture");
  program.ssaoEnabledLoc = dev->shader_param(p, "uSsaoEnabled");
}

/// The shadow parameters, all optional. The vocabulary is the forward
/// path's: one atlas sampler and one matrix array per shadow kind, and
/// packed vec4 payloads.
void resolve_shadow_params(DeferredLightingProgram &program,
                           const RenderDevice *dev,
                           DeviceProgramHandle p) noexcept {
  program.shadowEnabledLoc = dev->shader_param(p, "uShadowEnabled");
  program.shadowAtlasLoc = dev->shader_param(p, "uShadowAtlas");
  program.shadowMatrixParam = dev->shader_param(p, "uShadowMatrix");
  program.cascadeSplitsParam = dev->shader_param(p, "uCascadeSplits");
  program.spotShadowEnabledLoc = dev->shader_param(p, "uSpotShadowEnabled");
  program.spotShadowAtlasLoc = dev->shader_param(p, "uSpotShadowAtlas");
  program.spotShadowMatrixParam = dev->shader_param(p, "uSpotShadowMatrix");
  program.spotShadowLightIdxParam =
      dev->shader_param(p, "uSpotShadowLightIdxVec");
  program.pointShadowEnabledLoc = dev->shader_param(p, "uPointShadowEnabled");
  for (std::size_t i = 0U; i < kMaxPointShadowLights; ++i) {
    char name[80] = {};
    std::snprintf(name, sizeof(name), "uPointShadowMap%zu", i);
    program.pointShadowMapLocs[i] = dev->shader_param(p, name);
  }
  program.pointShadowPosFarParam = dev->shader_param(p, "uPointShadowPosFar");
  program.pointShadowLightIdxParam =
      dev->shader_param(p, "uPointShadowLightIdxVec");
}

/// Reads the lighting program and its parameters; false when the program
/// or a required parameter is missing.
bool resolve_lighting(DeferredLightingProgram &program,
                      const RenderDevice *dev) noexcept {
  program.program = shader_device_program(program.shader);
  const DeviceProgramHandle p = program.program;
  if (p == kInvalidDeviceProgram) {
    return false;
  }
  const bool ok = resolve_scene_params(program, dev, p);
  resolve_surface_params(program, dev, p);
  resolve_shadow_params(program, dev, p);
  return ok;
}

/// Reads the debug program and its parameters, all REQUIRED: one missing
/// clears the program, which the deferred path checks before drawing it.
bool resolve_debug(GBufferDebugProgram &program,
                   const RenderDevice *dev) noexcept {
  program.program = shader_device_program(program.shader);
  const DeviceProgramHandle p = program.program;
  if (p == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  program.albedoLoc = required_param(&ok, dev, p, "uGBufferAlbedo");
  program.normalLoc = required_param(&ok, dev, p, "uGBufferNormal");
  program.emissiveLoc = required_param(&ok, dev, p, "uGBufferEmissive");
  program.depthLoc = required_param(&ok, dev, p, "uGBufferDepth");
  program.modeLoc = required_param(&ok, dev, p, "uDebugMode");
  if (!ok) {
    program.program = kInvalidDeviceProgram;
  }
  return ok;
}

} // namespace

bool resolve_deferred_lighting_pass(DeferredLightingResources &pass,
                                    const RenderDevice *dev) noexcept {
  pass.available =
      resolve_lighting(pass.lighting, dev) && (pass.lightDataBuffer != nullptr);
  if ((pass.debug.shader != kInvalidShaderProgram) &&
      !resolve_debug(pass.debug, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "G-Buffer debug lost required uniforms on shader "
                      "reload; disabled");
  }
  return pass.available;
}

bool init_deferred_lighting_pass(DeferredLightingResources &pass,
                                 const RenderDevice *dev) noexcept {
  if (!device_runs_deferred(dev)) {
    return false;
  }
  pass.lighting.shader = load_configured_shader_program(
      "fullscreen.vert", "deferred_lighting.frag");
  pass.lightDataBuffer = new (std::nothrow) float[kLightDataBufferSize];
  pass.available =
      resolve_lighting(pass.lighting, dev) && (pass.lightDataBuffer != nullptr);
  if (!pass.available) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "deferred lighting: its program, a required uniform "
                      "or its light data is unavailable; views draw "
                      "forward");
    return false;
  }
  pass.debug.shader =
      load_configured_shader_program("fullscreen.vert", "gbuffer_debug.frag");
  if (!resolve_debug(pass.debug, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "G-Buffer debug shader not available");
  }
  return true;
}

void release_deferred_lighting_pass(DeferredLightingResources &pass,
                                    const RenderDevice *dev) noexcept {
  for (const ShaderProgramHandle shader :
       {pass.lighting.shader, pass.debug.shader}) {
    if (shader != kInvalidShaderProgram) {
      destroy_shader_program(shader);
    }
  }
  if ((pass.lightData != kInvalidDeviceTexture) && (dev != nullptr)) {
    dev->destroy_texture(pass.lightData);
  }
  delete[] pass.lightDataBuffer;
  pass.lightDataBuffer = nullptr;
  pass.lightData = kInvalidDeviceTexture;
  pass.available = false;
}

void release_deferred_lighting_targets(DeferredLightingViewTargets &targets,
                                       const RenderDevice *dev) noexcept {
  if ((targets.tileLightTex != kInvalidDeviceTexture) && (dev != nullptr)) {
    dev->destroy_texture(targets.tileLightTex);
  }
  targets = DeferredLightingViewTargets{};
}

} // namespace engine::renderer

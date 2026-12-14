// Declares the deferred lighting pass's state: its lighting and G-buffer
// debug programs and the parameters they read, the light data texture,
// and the scratch its light culling fills, kept by the frame pass set; and
// each view's tile light texture. The pass itself is the deferred path
// (command_buffer_flush_internal.h).

#pragma once

#include "engine/core/nothrow_buffer.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"

#include <array>

namespace engine::renderer {

/// The deferred lighting program and its parameters.
struct DeferredLightingProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  /// REQUIRED: the four G-buffer samplers (samplers default to unit 0, so
  /// a dropped binding reads the wrong texture), the tile and light-data
  /// textures with the tile counts the shader divides by, the inverse
  /// view and projection it reconstructs positions with, the directional
  /// lights, the camera and the light counts. uTileCountY and uScreenSize
  /// are read by no shader today, and a conforming compiler may strip
  /// them, so they stay optional.
  ShaderParam gbufferAlbedoLoc{};
  ShaderParam gbufferNormalLoc{};
  ShaderParam gbufferEmissiveLoc{};
  ShaderParam gbufferDepthLoc{};
  ShaderParam tileLightTexLoc{};
  ShaderParam tileCountXLoc{};
  ShaderParam tileCountYLoc{};
  ShaderParam tileTableRowTilesLoc{};
  ShaderParam invProjectionLoc{};
  ShaderParam invViewLoc{};
  ShaderParam dirLightCountLoc{};
  ShaderParam dirLightDirLoc{};
  ShaderParam dirLightColorLoc{};
  ShaderParam cameraPosLoc{};
  ShaderParam cameraForwardOrthoLoc{};
  ShaderParam screenSizeLoc{};
  ShaderParam pointLightCountLoc{};
  ShaderParam spotLightCountLoc{};
  ShaderParam lightDataTexLoc{};

  /// Optional: distance and height fog, off without their parameters.
  ShaderParam fogModeLoc{};
  ShaderParam fogStartLoc{};
  ShaderParam fogEndLoc{};
  ShaderParam fogDensityLoc{};
  ShaderParam fogColorLoc{};
  ShaderParam heightFogEnabledLoc{};
  ShaderParam heightFogBaseHeightLoc{};
  ShaderParam heightFogDensityLoc{};
  ShaderParam heightFogFalloffLoc{};
  ShaderParam heightFogStepCountLoc{};

  /// Optional: image-based lighting, the reflection probe's box, and
  /// SSAO, each behind its enable flag.
  ShaderParam iblEnabledLoc{};
  ShaderParam irradianceMapLoc{};
  ShaderParam prefilteredMapLoc{};
  ShaderParam brdfLutLoc{};
  ShaderParam prefilteredMipsLoc{};
  ShaderParam probeBoxMinLoc{};
  ShaderParam probeBoxMaxLoc{};
  ShaderParam probeCenterLoc{};
  ShaderParam ssaoTextureLoc{};
  ShaderParam ssaoEnabledLoc{};

  /// Optional: the cascade, spot and point shadows, each behind its
  /// enable flag.
  ShaderParam shadowEnabledLoc{};
  ShaderParam shadowAtlasLoc{};
  ShaderParam shadowMatrixParam{};
  ShaderParam cascadeSplitsParam{};
  ShaderParam spotShadowEnabledLoc{};
  ShaderParam spotShadowAtlasLoc{};
  ShaderParam spotShadowMatrixParam{};
  ShaderParam spotShadowLightIdxParam{};
  ShaderParam pointShadowEnabledLoc{};
  ShaderParam pointShadowPosFarParam{};
  ShaderParam pointShadowLightIdxParam{};
  std::array<ShaderParam, kMaxPointShadowLights> pointShadowMapLocs{};
};

/// The G-buffer debug view's program: every parameter REQUIRED, and the
/// program cleared when one is missing, which the deferred path checks.
struct GBufferDebugProgram final {
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam albedoLoc{};
  ShaderParam normalLoc{};
  ShaderParam emissiveLoc{};
  ShaderParam depthLoc{};
  ShaderParam modeLoc{};
};

/// The pass's programs and the buffers its light culling fills, shared by
/// every view. Without the lighting program the pass is unavailable and
/// the view draws forward.
struct DeferredLightingResources final {
  bool available = false;
  DeferredLightingProgram lighting{};
  GBufferDebugProgram debug{};
  /// The per-light data texture the lighting reads (light_culling.h), and
  /// the kLightDataBufferSize floats it is packed from.
  DeviceTextureHandle lightData{};
  float *lightDataBuffer = nullptr;
  /// The tile table light culling fills: grow-only and allocated without
  /// throwing, so a failed grow leaves it empty and the frame draws without
  /// its local lights rather than terminating.
  core::NothrowBuffer<float> tiles;
};

/// One view's tile light texture, sized to its tile table: one texel row
/// per tile row, kTileDataWidth texels per tile along x, since one row per
/// tile overflowed Direct3D's 16384 dimension cap at 4K. A changed size
/// recreates it.
struct DeferredLightingViewTargets final {
  DeviceTextureHandle tileLightTex{};
  int tileLightTexWidth = 0;
  int tileLightTexHeight = 0;
};

} // namespace engine::renderer

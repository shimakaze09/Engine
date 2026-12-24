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
  /// REQUIRED: the five G-buffer samplers (samplers default to unit 0, so
  /// a dropped binding reads the wrong texture), the light table with the
  /// tile counts the shader divides by, the inverse
  /// view and projection it reconstructs positions with, the directional
  /// lights, the camera and the light counts. uTileCountY and uScreenSize
  /// are read by no shader today, and a conforming compiler may strip
  /// them, so they stay optional.
  ShaderParam gbufferAlbedoLoc{};
  ShaderParam gbufferNormalLoc{};
  ShaderParam gbufferEmissiveLoc{};
  ShaderParam gbufferDepthLoc{};
  ShaderParam gbufferLayersLoc{};
  ShaderParam lightTableLoc{};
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
  ShaderParam ssaoDirectLoc{};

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
  /// The kLightDataBufferSize floats the per-light rows are packed into
  /// before they are copied into a view's light table.
  float *lightDataBuffer = nullptr;
  /// A view's light table as it is uploaded (LightTableLayout): the
  /// per-light rows, then the tile table light culling fills. Grow-only and
  /// allocated without throwing, so a failed grow leaves it short and the
  /// frame draws without its local lights rather than terminating.
  core::NothrowBuffer<float> tiles;
};

/// One view's light table texture (LightTableLayout), sized to its tile
/// table: kTileDataWidth texels per tile along x and the tile rows under
/// the per-light rows, wrapped so no side passes the device's texture
/// limit (Direct3D's 16384 at 4K and up). A changed size recreates it.
struct DeferredLightingViewTargets final {
  DeviceTextureHandle lightTable{};
  int lightTableWidth = 0;
  int lightTableHeight = 0;
};

} // namespace engine::renderer

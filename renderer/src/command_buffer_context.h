// Declares private renderer command buffer context state.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "particle_pass_state.h"
#include "dof_pass_state.h"
#include "motion_blur_pass_state.h"
#include "taa_pass_state.h"
#include "velocity_pass_state.h"
#include "engine/core/cvar.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/math/mat4.h"
#include "engine/math/vec4.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/device_conventions.h"
#include "engine/renderer/environment_lighting.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/reflection_probes.h"
#include "engine/renderer/render_settings.h"
#include "engine/renderer/renderer_frame_stats.h"
#include "engine/renderer/scene_capture.h"
#include "engine/renderer/scene_lights.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/program_parameters.h"
#include "engine/renderer/shadow_map.h"

namespace engine::renderer {

inline constexpr std::size_t kForwardMaxPointLights = 8U;
inline constexpr std::size_t kForwardMaxSpotLights = 8U;

/// Uniform-buffer binding index shared by every skinned shader variant's
/// BonePalette block.

/// Stores per-instance attributes uploaded for static mesh instancing.
struct InstanceAttributes final {
  math::Mat4 model = math::Mat4();
  math::Vec4 foliage = math::Vec4(0.0F, 0.0F, 0.0F, 0.0F);
};

/// Device resources backing one scene-capture render target slot.
struct SceneCaptureTarget final {
  DeviceTextureHandle colorTexture{};
  DeviceTextureHandle depthTexture{};
  RenderTargetHandle target{};
  // Stable external texture-system handle materials can reference; keeps
  // pointing at colorTexture across lazy target (re)creation.
  TextureHandle textureHandle = kInvalidTextureHandle;
  int width = 0;
  int height = 0;
};

/// The tuning cvars the flush passes read every frame, held as handle
/// references so steady-state reads take no lock and scan no name: the
/// flush is the hot path and must not contend with console writes. Live
/// tuning is unchanged, since a set by name is visible to the next read.
/// The table is renderer-owned state and resets with the backend, after
/// which each reference re-resolves on its next use.
struct FlushCVars final {
  core::CVarRef deferred{"r_deferred"};
  core::CVarRef gbufferDebug{"r_gbuffer_debug"};
  core::CVarRef tileTableMaxDimension{"r_tile_table_max_dimension"};
  core::CVarRef ssao{"r_ssao"};
  core::CVarRef ssaoRadius{"r_ssao_radius"};
  core::CVarRef ssaoBias{"r_ssao_bias"};
  core::CVarRef bloom{"r_bloom"};
  core::CVarRef bloomThreshold{"r_bloom_threshold"};
  core::CVarRef bloomIntensity{"r_bloom_intensity"};
  core::CVarRef autoExposure{"r_auto_exposure"};
  core::CVarRef autoExposureSpeed{"r_auto_exposure_speed"};
  core::CVarRef autoExposureMin{"r_auto_exposure_min"};
  core::CVarRef autoExposureMax{"r_auto_exposure_max"};
  core::CVarRef exposure{"r_exposure"};
  core::CVarRef tonemapOperator{"r_tonemap_operator"};
  core::CVarRef fxaa{"r_fxaa"};
  core::CVarRef taa{"r_taa"};
  core::CVarRef presentScene{"r_present_scene"};
  core::CVarRef shadows{"r_shadows"};
  core::CVarRef shadowLambda{"r_shadow_lambda"};
  core::CVarRef shadowCache{"r_shadow_cache"};
  core::CVarRef shadowDebug{"r_shadow_debug"};
  core::CVarRef spotShadows{"r_spot_shadows"};
  core::CVarRef pointShadows{"r_point_shadows"};
  core::CVarRef fogMode{"r_fog_mode"};
  core::CVarRef fogStart{"r_fog_start"};
  core::CVarRef fogEnd{"r_fog_end"};
  core::CVarRef fogDensity{"r_fog_density"};
  core::CVarRef fogColor{"r_fog_color"};
  core::CVarRef heightFog{"r_height_fog"};
  core::CVarRef heightFogBase{"r_height_fog_base"};
  core::CVarRef heightFogDensity{"r_height_fog_density"};
  core::CVarRef heightFogFalloff{"r_height_fog_falloff"};
  core::CVarRef heightFogSteps{"r_height_fog_steps"};
  core::CVarRef skyModel{"r_sky_model"};
  core::CVarRef skyTurbidity{"r_sky_turbidity"};
  core::CVarRef skyGroundAlbedo{"r_sky_ground_albedo"};
  // The IBL bake gates and sizes: read at the top of every flush to decide
  // whether the cached environment maps and BRDF LUT are current.
  core::CVarRef envPrefilter{"r_env_prefilter"};
  core::CVarRef envPrefilterSize{"r_env_prefilter_size"};
  core::CVarRef envPrefilterMips{"r_env_prefilter_mips"};
  core::CVarRef envIrradiance{"r_env_irradiance"};
  core::CVarRef envIrradianceSize{"r_env_irradiance_size"};
  core::CVarRef envBrdfLut{"r_env_brdf_lut"};
  core::CVarRef envBrdfLutSize{"r_env_brdf_lut_size"};
};

// Defined in command_buffer_sky.h; the backend caches the parsed value of
// r_sky_model so the per-frame selection reads no string.
enum class SkyModel : std::uint8_t;

/// One alpha-mask shadow program (the MASKED variant of a shadow depth
/// program): the transform uniforms its opaque counterpart takes, plus the
/// opacity mask, cutoff and UV transform it discards against. A field the
/// variant does not declare stays an invalid param.
struct MaskedShadowProgram final {
  ShaderProgramHandle shaderHandle{};
  DeviceProgramHandle program{};
  ShaderParam lightMvpLoc{};
  ShaderParam modelLoc{};    // point variant
  ShaderParam lightPosLoc{}; // point variant
  ShaderParam farPlaneLoc{}; // point variant
  ShaderParam bonesParam{};  // skinned variant, mat4[kMaxSkinPaletteJoints]
  ShaderParam opacityMaskLoc{};
  ShaderParam alphaCutoffLoc{};
  ShaderParam uvTilingLoc{};
  ShaderParam uvOffsetLoc{};
};

/// What one render view owns: everything sized to its drawable or carrying
/// history from its own previous frames. Programs, the spot and point
/// shadow maps, IBL and fallbacks are shared by every view and stay on
/// BackendState; each view's cascade atlas is ShadowMapState::atlases[view].
struct RenderViewResources final {
  // Tracked drawable dimensions for pass resource resize.
  int lastWidth = 0;
  int lastHeight = 0;

  // Tile light texture (cpu-updatable, uploaded each frame by CPU
  // culling). 2-D layout: one texel row per tile ROW, kTileDataWidth
  // texels per tile along x — one row per tile overflowed D3D's 16384
  // dimension cap at 4K. The allocated dimensions
  // are tracked so any viewport change recreates it.
  DeviceTextureHandle tileLightTex{};
  int tileLightTexWidth = 0;
  int tileLightTexHeight = 0;

  // Bloom mip chain resources (managed internally).
  static constexpr int kBloomMipLevels = 6;
  DeviceTextureHandle bloomMipTextures[kBloomMipLevels] = {};
  RenderTargetHandle bloomMipTargets[kBloomMipLevels] = {};
  int bloomMipWidths[kBloomMipLevels] = {};
  int bloomMipHeights[kBloomMipLevels] = {};
  int bloomAllocatedWidth = 0;
  int bloomAllocatedHeight = 0;

  // Luminance mip chain for averaging.
  static constexpr int kLuminanceMipLevels = 7;
  DeviceTextureHandle lumMipTextures[kLuminanceMipLevels] = {};
  RenderTargetHandle lumMipTargets[kLuminanceMipLevels] = {};
  int lumMipWidths[kLuminanceMipLevels] = {};
  int lumMipHeights[kLuminanceMipLevels] = {};
  int lumAllocatedWidth = 0;
  int lumAllocatedHeight = 0;

  // Temporal adaptation targets (see BackendState's exposure programs).
  DeviceTextureHandle exposureTextures[2] = {};
  RenderTargetHandle exposureTargets[2] = {};
  /// The target holding the latest exposure.
  int exposureCurrent = 0;
  /// Whether exposureTargets[exposureCurrent] holds an adapted value.
  /// False once the targets are (re)created or auto exposure pauses, so
  /// the next adaptation starts at its target instead of blending from
  /// an undefined texel.
  bool exposureValid = false;
  /// Frame time of the last adaptation, for its blend step.
  float lastExposureTimeSeconds = 0.0F;

  // Directional shadow cache, per cascade: the key of what this view last
  // drew into that tile of its own atlas (CascadeCacheKeys), and whether
  // the tile may be reused under it. Never valid for a cascade a posed
  // skinned caster reaches, nor for one drawn on a frame the device dropped
  // an operation from or applied a swapchain reset to
  // (RenderDevice::frame_applies_reset).
  std::array<std::uint64_t, kShadowCascadeCount> cascadeCacheKeys{};
  std::array<bool, kShadowCascadeCount> cascadeCacheValid{};

  /// The camera this view is rendering, or rendered last.
  CameraState camera{};
  /// Frames this view has rendered its scene in.
  std::uint64_t renderedFrames = 0U;
  /// Whether the last flush drew the scene into this view's targets; when
  /// it did not, they hold an older frame.
  bool hasImage = false;

  /// Whether this view's last post chain ended in sceneColor (FXAA ran)
  /// rather than finalColor.
  bool fxaaApplied = false;

  /// This view's temporal anti-aliasing history (taa_pass.h).
  TaaViewHistory taa{};
  /// This view's velocity, which temporal AA reads (velocity_pass.h).
  VelocityViewTarget velocity{};
  /// This view's depth-of-field targets (dof_pass.h).
  DofViewTargets dof{};
  /// This view's motion blur targets (motion_blur_pass.h).
  MotionBlurViewTargets motionBlur{};
};

/// Owns private GPU backend state for command buffer rendering.

/// What an IBL environment is baked from: the cubemap sampled, the texture
/// it belongs to with its generation (bgfx reuses a destroyed texture's
/// device handle, so the device handle alone would take a new environment
/// for the one it replaced), and a version its owner bumps each time it
/// renders new contents into the same texture.
struct IblBakeSource final {
  DeviceTextureHandle cubemap{};
  TextureHandle texture{};
  std::uint32_t version = 0U;

  friend bool operator==(const IblBakeSource &,
                         const IblBakeSource &) noexcept = default;
};

/// One baked image-based-light environment: the specular prefilter chain
/// and the diffuse irradiance cube, each with what it was baked from and
/// at which size, so a bake reruns only when one of those changes.
struct IblEnvironmentSet final {
  DeviceTextureHandle prefilteredTexture{};
  IblBakeSource prefilteredSource{};
  int prefilteredFaceSize = 0;
  int prefilteredMipLevels = 0;
  DeviceTextureHandle irradianceTexture{};
  IblBakeSource irradianceSource{};
  int irradianceFaceSize = 0;
};

/// One reflection probe's GPU state: the cubemap its capture renders into,
/// the environment baked from it, and what that bake was taken for, so a
/// probe is captured again only when one of those changes.
struct ReflectionProbeSlot final {
  /// Whether the slot holds a probe, and which (its request id).
  bool used = false;
  std::uint64_t id = 0U;
  /// The request, sky and bake generation the slot was last captured for;
  /// `captured` is false until the first capture attempt.
  bool captured = false;
  ReflectionProbeRequest capturedFor{};
  TextureHandle capturedSky{};
  std::uint8_t capturedSkyModel = 0U;
  std::uint32_t capturedGeneration = 0U;
  std::uint32_t bakeCount = 0U;
  DeviceTextureHandle captureCube{};
  DeviceTextureHandle captureDepth{};
  int captureFaceSize = 0;
  /// Bumped per capture so the environment bake sees new contents under
  /// the same cube handle.
  std::uint32_t captureVersion = 0U;
  IblEnvironmentSet environment{};
};

struct BackendState final {
  static constexpr int kBloomMipLevels = RenderViewResources::kBloomMipLevels;
  static constexpr int kLuminanceMipLevels =
      RenderViewResources::kLuminanceMipLevels;
  /// Per-view resources, indexed by RenderViewId; the flush selects one.
  std::array<RenderViewResources, kMaxRenderViews> views{};
  /// The view the current or last flush rendered.
  std::size_t currentView = 0U;
  RenderViewResources &view() noexcept { return views[currentView]; }
  /// The current view's cascade atlas, which its lighting samples.
  DeviceTextureHandle cascade_atlas() const noexcept {
    return shadowState.atlases[currentView].depthTexture;
  }
  const RenderViewResources &view() const noexcept {
    return views[currentView];
  }
  bool initialized = false;
  bool failed = false;
  /// Whether this backend's frame pass table has been checked
  /// (validate_frame_passes); it is, before its first view draws.
  bool framePassesChecked = false;
  /// Why the backend failed, for scene_rendering_failure(); empty while
  /// `failed` is false.
  std::array<char, 640> failureReason{};

  // Snapshot of shader_reload_epoch() the cached program ids and uniform
  // locations below were resolved against; a mismatch at flush time
  // triggers refresh_backend_program_state.
  std::uint64_t programCacheEpoch = 0U;

  // Fallback shader (kept for compatibility).
  ShaderProgramHandle defaultShaderHandle{};
  DeviceProgramHandle defaultProgram{};

  // PBR shader.
  ShaderProgramHandle pbrShaderHandle{};
  DeviceProgramHandle pbrProgram{};
  // Instanced sibling (INSTANCED vertex variant): loaded only on
  // backends without a runtime instancing toggle (bgfx); batches bind
  // it instead of setting uUseInstancing. Uniform values carry over
  // through the backend's global-by-name registry.
  ShaderProgramHandle pbrInstancedShaderHandle{};
  DeviceProgramHandle pbrInstancedProgram{};

  // One forward program per registered shading program, so the flush
  // binds by a draw's program id rather than by name. The shipped
  // presets register at their enumerator's id — the physically-based one
  // holding a second reference to pbrProgram, the others the same source
  // cooked with their own define — and an id nothing registered reads an
  // empty entry, which is how the flush knows to fall back to the
  // physically-based program and say so once.
  //
  // Their uniform values come from the pbr* locations above: this
  // backend's parameter tokens are global-registry indices, so a
  // program declaring the same uniform names shares them, which is why
  // adding a program needs no second parameter family.
  //
  // The handles sit beside the device programs because a reload replaces
  // and destroys the device program behind a handle: refresh_shading_-
  // programs re-reads every registered entry from the handle that
  // produced it, and register_shading_program is the only writer of
  // either array.
  /// Indexed by program id, sized to what a draw key can name, so a key
  /// naming an unregistered program reads an empty entry rather than
  /// running off the end of a three-entry table.
  ShaderProgramHandle shadingProgramShaderHandles[kMaxShadingPrograms]{};
  DeviceProgramHandle shadingPrograms[kMaxShadingPrograms]{};
  /// Each shading program's skinned sibling, indexed the same way: the
  /// same fragment cooked with SKINNED over pbr_skinned.vs.sc, bound for
  /// a draw whose mesh carries a skin and whose command names a palette.
  /// An empty entry leaves that model's skinned draws in bind pose, said
  /// once. Written by register_shading_program's skinned counterpart and
  /// re-read by refresh_shading_programs, like the table above.
  ShaderProgramHandle shadingSkinnedShaderHandles[kMaxShadingPrograms]{};
  DeviceProgramHandle shadingSkinnedPrograms[kMaxShadingPrograms]{};
  /// The skinned siblings' palette, u_bones: a name of its own so no
  /// other pass's upload cache can describe its value.
  ShaderParam forwardBonesParam{};

  // PBR uniform locations.
  ShaderParam pbrModelLocation{};
  ShaderParam pbrMvpLocation{};
  ShaderParam pbrNormalMatrixLocation{};
  ShaderParam pbrAlbedoLocation{};
  ShaderParam pbrRoughnessLocation{};
  ShaderParam pbrMetallicLocation{};
  ShaderParam pbrTimeLocation{};
  ShaderParam pbrCameraPosLocation{};
  ShaderParam pbrCameraForwardOrthoLocation{};
  ShaderParam pbrIblEnabledLoc{};
  ShaderParam pbrIrradianceMapLoc{};
  ShaderParam pbrPrefilteredMapLoc{};
  ShaderParam pbrBrdfLutLoc{};
  ShaderParam pbrPrefilteredMipsLoc{};
  ShaderParam pbrHasAlbedoTextureLocation{};
  ShaderParam pbrAlbedoMapLocation{};
  ShaderParam pbrOpacityLocation{};
  //: texture-backed PBR material slots (forward program).
  ShaderParam pbrEmissiveLocation{};
  ShaderParam pbrHasMetallicRoughnessTextureLocation{};
  ShaderParam pbrMetallicRoughnessMapLocation{};
  ShaderParam pbrHasEmissiveTextureLocation{};
  ShaderParam pbrEmissiveMapLocation{};
  ShaderParam pbrHasOcclusionTextureLocation{};
  ShaderParam pbrOcclusionMapLocation{};
  ShaderParam pbrHasOpacityTextureLocation{};
  ShaderParam pbrOpacityMapLocation{};
  ShaderParam pbrAlphaModeLocation{};
  ShaderParam pbrAlphaCutoffLocation{};
  ShaderParam pbrUvTilingLocation{};
  ShaderParam pbrUvOffsetLocation{};
  ShaderParam pbrViewLocation{};
  ShaderParam pbrViewProjectionLocation{};
  ShaderParam pbrUseInstancingLocation{};
  ShaderParam pbrFoliageWindStrengthLocation{};
  ShaderParam pbrFoliageWindFrequencyLocation{};
  ShaderParam pbrFoliagePhaseLocation{};
  ShaderParam pbrFogModeLocation{};
  ShaderParam pbrFogStartLocation{};
  ShaderParam pbrFogEndLocation{};
  ShaderParam pbrFogDensityLocation{};
  ShaderParam pbrFogColorLocation{};
  ShaderParam pbrHeightFogEnabledLocation{};
  ShaderParam pbrHeightFogBaseHeightLocation{};
  ShaderParam pbrHeightFogDensityLocation{};
  ShaderParam pbrHeightFogFalloffLocation{};
  ShaderParam pbrHeightFogStepCountLocation{};
  // Lights (flat array vocabulary: packed
  // vec4 element arrays uploaded through set_param_vec4_array).
  ShaderParam pbrDirLightCountLocation{};
  ShaderParam pbrDirLightDirectionParam{};     // vec4[N]: xyz direction
  ShaderParam pbrDirLightColorParam{};         // vec4[N]: rgb color, w intensity
  ShaderParam pbrPointLightCountLocation{};
  ShaderParam pbrPointLightPosRadiusParam{};   // vec4[N]: xyz pos, w radius
  ShaderParam pbrPointLightColorParam{};       // vec4[N]: rgb color, w intensity
  ShaderParam pbrSpotLightCountLocation{};
  ShaderParam pbrSpotLightPosRadiusParam{};    // vec4[N]: xyz pos, w radius
  ShaderParam pbrSpotLightDirInnerParam{};     // vec4[N]: xyz dir, w innerCone
  ShaderParam pbrSpotLightColorParam{};        // vec4[N]: rgb color, w intensity
  ShaderParam pbrSpotLightParamsParam{};       // vec4[N]: x outerCone

  // PBR forward shadow uniforms (matrices as one mat4 array; cascade
  // splits and shadow-light indices packed into single vec4s; the
  // cascade and spot maps are depth atlases behind one sampler
  // each; only the point cubes stay per-slot).
  ShaderParam pbrShadowEnabledLoc{};
  ShaderParam pbrShadowAtlasLoc{};
  ShaderParam pbrShadowMatrixParam{};          // mat4[kShadowCascadeCount]
  ShaderParam pbrCascadeSplitsParam{};         // vec4: split per cascade
  ShaderParam pbrSpotShadowEnabledLoc{};
  ShaderParam pbrSpotShadowAtlasLoc{};
  ShaderParam pbrSpotShadowMatrixParam{};      // mat4[kMaxSpotShadowLights]
  ShaderParam pbrSpotShadowLightIdxParam{};    // vec4: light index per slot
  ShaderParam pbrPointShadowEnabledLoc{};
  std::array<ShaderParam, kMaxPointShadowLights> pbrPointShadowMapLocs{};
  ShaderParam pbrPointShadowPosFarParam{};     // vec4[N]: xyz pos, w far
  ShaderParam pbrPointShadowLightIdxParam{};   // vec4: light index per slot

  // Tonemap shader.
  ShaderProgramHandle tonemapShaderHandle{};
  DeviceProgramHandle tonemapProgram{};
  ShaderParam tonemapSceneColorLocation{};
  ShaderParam tonemapExposureLocation{};
  ShaderParam tonemapExposureTextureLoc{};
  ShaderParam tonemapAutoExposureLoc{};
  ShaderParam tonemapOperatorLocation{};
  // The colour grade: strength and cell count, and the LUT strip's
  // sampler (stage 3). Optional, like the bloom inputs.
  ShaderParam tonemapGradingLoc{};
  ShaderParam tonemapGradingLutLoc{};

  // FXAA shader.
  ShaderProgramHandle fxaaShaderHandle{};
  DeviceProgramHandle fxaaProgram{};
  ShaderParam fxaaInputTextureLocation{};
  ShaderParam fxaaTexelSizeLocation{};

  // Present blit: player mode's final-image draw to the back buffer
  // — the editor overlay otherwise carries the
  // scene texture to the swapchain.
  ShaderProgramHandle presentBlitShaderHandle{};
  DeviceProgramHandle presentBlitProgram{};
  ShaderParam presentBlitInputLoc{};

  // Attribute-less geometry for fullscreen triangles.
  DeviceGeometryHandle emptyGeometry{};
  // 1x1 fallbacks bound to disabled sampler slots: Vulkan-family
  // backends require every declared sampler's descriptor valid at draw
  // (2D for the shadow-map slots, cube for point-shadow/IBL slots),
  // where GL merely tolerates unbound units on untaken branches.
  DeviceTextureHandle fallbackTexture2D{};
  DeviceTextureHandle fallbackCubemap{};

  // Skybox shader and cube geometry.
  bool skyboxAvailable = false;
  ShaderProgramHandle skyboxShaderHandle{};
  DeviceProgramHandle skyboxProgram{};
  ShaderParam skyboxViewLoc{};
  ShaderParam skyboxProjectionLoc{};
  ShaderParam skyboxTextureLoc{};
  DeviceGeometryHandle skyboxGeometry{};
  DeviceBufferHandle skyboxVertexBuffer{};

  bool preethamSkyAvailable = false;
  ShaderProgramHandle preethamSkyShaderHandle{};
  DeviceProgramHandle preethamSkyProgram{};
  ShaderParam preethamSkyViewLoc{};
  ShaderParam preethamSkyProjectionLoc{};
  ShaderParam preethamSkySunDirectionLoc{};
  ShaderParam preethamSkyTurbidityLoc{};

  bool hosekSkyAvailable = false;
  ShaderProgramHandle hosekSkyShaderHandle{};
  DeviceProgramHandle hosekSkyProgram{};
  ShaderParam hosekSkyViewLoc{};
  ShaderParam hosekSkyProjectionLoc{};
  ShaderParam hosekSkySunDirectionLoc{};
  ShaderParam hosekSkyTurbidityLoc{};
  ShaderParam hosekSkyGroundAlbedoLoc{};

  bool environmentPrefilterAvailable = false;
  ShaderProgramHandle environmentPrefilterShaderHandle{};
  DeviceProgramHandle environmentPrefilterProgram{};
  ShaderParam environmentPrefilterViewLoc{};
  ShaderParam environmentPrefilterProjectionLoc{};
  ShaderParam environmentPrefilterTextureLoc{};
  ShaderParam environmentPrefilterRoughnessLoc{};

  bool environmentIrradianceAvailable = false;
  ShaderProgramHandle environmentIrradianceShaderHandle{};
  DeviceProgramHandle environmentIrradianceProgram{};
  ShaderParam environmentIrradianceViewLoc{};
  ShaderParam environmentIrradianceProjectionLoc{};
  ShaderParam environmentIrradianceTextureLoc{};

  bool environmentBrdfLutAvailable = false;
  ShaderProgramHandle environmentBrdfLutShaderHandle{};
  DeviceProgramHandle environmentBrdfLutProgram{};
  DeviceTextureHandle brdfLutTexture{};
  int brdfLutSize = 0;

  // The sky's environment, baked from the active skybox cubemap.
  IblEnvironmentSet skyEnvironment{};
  // Reflection probes' captures and environments, matched to requests by
  // id; a view's camera picks the one lighting it.
  std::array<ReflectionProbeSlot, kMaxReflectionProbes> reflectionProbes{};
  ShaderParam pbrProbeBoxMinLoc{};
  ShaderParam pbrProbeBoxMaxLoc{};
  ShaderParam pbrProbeCenterLoc{};
  ShaderParam dlProbeBoxMinLoc{};
  ShaderParam dlProbeBoxMaxLoc{};
  ShaderParam dlProbeCenterLoc{};

  // Deferred rendering state.
  bool deferredAvailable = false;

  // G-Buffer shader.
  ShaderProgramHandle gbufferShaderHandle{};
  DeviceProgramHandle gbufferProgram{};
  // Instanced sibling; same selection rule as pbrInstancedProgram.
  ShaderProgramHandle gbufferInstancedShaderHandle{};
  DeviceProgramHandle gbufferInstancedProgram{};
  // Depth-seed pass (loaded when !caps.depthBlit): copies the G-buffer
  // depth into the scene target with a fullscreen draw before the
  // depth-tested sky pass.
  ShaderProgramHandle depthCopyShaderHandle{};
  DeviceProgramHandle depthCopyProgram{};
  ShaderParam depthCopyDepthLoc{};
  ShaderParam gbufModelLoc{};
  ShaderParam gbufViewLoc{};
  ShaderParam gbufProjectionLoc{};
  ShaderParam gbufNormalMatrixLoc{};
  ShaderParam gbufUseInstancingLoc{};
  ShaderParam gbufTimeLoc{};
  ShaderParam gbufFoliageWindStrengthLoc{};
  ShaderParam gbufFoliageWindFrequencyLoc{};
  ShaderParam gbufFoliagePhaseLoc{};
  ShaderParam gbufAlbedoLoc{};
  ShaderParam gbufHasAlbedoTextureLoc{};
  ShaderParam gbufAlbedoTextureLoc{};
  ShaderParam gbufMetallicLoc{};
  ShaderParam gbufRoughnessLoc{};
  ShaderParam gbufAOLoc{};
  ShaderParam gbufEmissiveLoc{};
  //: texture-backed PBR material slots (static G-buffer program).
  ShaderParam gbufHasMetallicRoughnessTextureLoc{};
  ShaderParam gbufMetallicRoughnessTextureLoc{};
  ShaderParam gbufHasEmissiveTextureLoc{};
  ShaderParam gbufEmissiveTextureLoc{};
  ShaderParam gbufHasOcclusionTextureLoc{};
  ShaderParam gbufOcclusionTextureLoc{};
  ShaderParam gbufHasOpacityTextureLoc{};
  ShaderParam gbufOpacityTextureLoc{};
  ShaderParam gbufAlphaModeLoc{};
  ShaderParam gbufAlphaCutoffLoc{};
  ShaderParam gbufUvTilingLoc{};
  ShaderParam gbufUvOffsetLoc{};
  // Deferred lighting shader.
  ShaderProgramHandle deferredLightShaderHandle{};
  DeviceProgramHandle deferredLightProgram{};
  ShaderParam dlGBufAlbedoLoc{};
  ShaderParam dlGBufNormalLoc{};
  ShaderParam dlGBufEmissiveLoc{};
  ShaderParam dlGBufDepthLoc{};
  ShaderParam dlIblEnabledLoc{};
  ShaderParam dlIrradianceMapLoc{};
  ShaderParam dlPrefilteredMapLoc{};
  ShaderParam dlBrdfLutLoc{};
  ShaderParam dlPrefilteredMipsLoc{};
  ShaderParam dlTileLightTexLoc{};
  ShaderParam dlTileCountXLoc{};
  ShaderParam dlTileCountYLoc{};
  ShaderParam dlTileTableRowTilesLoc{};
  ShaderParam dlInvProjectionLoc{};
  ShaderParam dlInvViewLoc{};
  ShaderParam dlDirLightCountLoc{};
  ShaderParam dlDirLightDirLoc{};
  ShaderParam dlDirLightColorLoc{};
  ShaderParam dlCameraPosLoc{};
  ShaderParam dlCameraForwardOrthoLoc{};
  ShaderParam dlScreenSizeLoc{};
  ShaderParam dlFogModeLoc{};
  ShaderParam dlFogStartLoc{};
  ShaderParam dlFogEndLoc{};
  ShaderParam dlFogDensityLoc{};
  ShaderParam dlFogColorLoc{};
  ShaderParam dlHeightFogEnabledLoc{};
  ShaderParam dlHeightFogBaseHeightLoc{};
  ShaderParam dlHeightFogDensityLoc{};
  ShaderParam dlHeightFogFalloffLoc{};
  ShaderParam dlHeightFogStepCountLoc{};
  ShaderParam dlPointLightCountLoc{};
  ShaderParam dlSpotLightCountLoc{};

  // Deferred per-light data texture sampler (replaces per-light uniform
  // arrays, which exceeded the NVIDIA fragment uniform register limit).
  ShaderParam dlLightDataTexLoc{};

  // G-Buffer debug shader.
  ShaderProgramHandle gbufferDebugShaderHandle{};
  DeviceProgramHandle gbufferDebugProgram{};
  ShaderParam dbgGBufAlbedoLoc{};
  ShaderParam dbgGBufNormalLoc{};
  ShaderParam dbgGBufEmissiveLoc{};
  ShaderParam dbgGBufDepthLoc{};
  ShaderParam dbgModeLoc{};

  // Billboard particles drawn over the scene (particle_pass.h).
  ParticlePassResources particles{};
  // The temporal anti-aliasing resolve (taa_pass.h); each view keeps its
  // own history.
  TaaPassResources taa{};
  // The depth-of-field blur (dof_pass.h); each view keeps its own targets.
  DofPassResources dof{};
  // The velocity pass (velocity_pass.h); each view keeps its own target.
  VelocityPassResources velocity{};
  // The shutter's blur (motion_blur_pass.h); each view keeps its own
  // targets.
  MotionBlurPassResources motionBlur{};

  // Depth-tested debug line pass (positions+colors streamed each frame from
  // the core debug-draw queue).
  bool debugLineAvailable = false;
  ShaderProgramHandle debugLineShaderHandle{};
  DeviceProgramHandle debugLineProgram{};
  ShaderParam debugLineViewProjectionLoc{};
  DeviceGeometryHandle debugLineGeometry{};
  DeviceBufferHandle debugLineVbo{};

  // Grow-only nothrow-allocating scratch buffer: a failed grow
  // leaves this at zero capacity instead of terminating, and the downstream
  // dataSize < requiredSize check in cull_lights_tiled already degrades
  // gracefully (deferred lighting renders without local lights that frame).
  core::NothrowBuffer<float> tileBuffer;

  // Per-light data texture consumed by the deferred lighting shader
  // (uploaded each frame; fixed layout, see light_culling.h).
  DeviceTextureHandle lightDataTex{};
  std::array<float, kLightDataBufferSize> lightDataBuffer{};
  DeviceBufferHandle instanceMatrixBuffer{};
  // Grow-only nothrow-allocating scratch buffers: a failed grow
  // leaves the buffer empty instead of terminating; callers already treat a
  // too-small capacity as a safe degrade (fewer/no batches, non-instanced
  // draw fallback) rather than a correctness requirement on exact sizing.
  core::NothrowBuffer<InstanceAttributes> instanceAttributes;
  core::NothrowBuffer<StaticMeshBatch> staticMeshBatches;

  // Bloom state.
  ShaderProgramHandle bloomThresholdShaderHandle{};
  DeviceProgramHandle bloomThresholdProgram{};
  ShaderParam bloomThreshSceneColorLoc{};
  ShaderParam bloomThreshThresholdLoc{};

  ShaderProgramHandle bloomDownsampleShaderHandle{};
  DeviceProgramHandle bloomDownsampleProgram{};
  ShaderParam bloomDownInputLoc{};
  ShaderParam bloomDownTexelSizeLoc{};

  ShaderProgramHandle bloomUpsampleShaderHandle{};
  DeviceProgramHandle bloomUpsampleProgram{};
  ShaderParam bloomUpInputLoc{};
  ShaderParam bloomUpTexelSizeLoc{};

  // Tonemap bloom integration uniforms.
  ShaderParam tonemapBloomTextureLoc{};
  ShaderParam tonemapBloomIntensityLoc{};
  ShaderParam tonemapBloomEnabledLoc{};

  // SSAO state.
  bool ssaoAvailable = false;

  ShaderProgramHandle ssaoShaderHandle{};
  DeviceProgramHandle ssaoProgram{};
  ShaderParam ssaoDepthLoc{};
  ShaderParam ssaoNormalLoc{};
  ShaderParam ssaoNoiseLoc{};
  ShaderParam ssaoProjectionLoc{};
  ShaderParam ssaoViewLoc{};
  ShaderParam ssaoNoiseScaleLoc{};
  ShaderParam ssaoRadiusLoc{};
  ShaderParam ssaoBiasLoc{};
  ShaderParam ssaoSamplesParam{}; // vec4[32]: hemisphere kernel (xyz)
  ShaderParam ssaoInvProjectionLoc{};

  ShaderProgramHandle ssaoBlurShaderHandle{};
  DeviceProgramHandle ssaoBlurProgram{};
  ShaderParam ssaoBlurInputLoc{};
  ShaderParam ssaoBlurTexelSizeLoc{};

  // Deferred lighting SSAO uniforms.
  ShaderParam dlSsaoTextureLoc{};
  ShaderParam dlSsaoEnabledLoc{};

  // SSAO sampling resources.
  DeviceTextureHandle ssaoNoiseTexture{};
  float ssaoKernel[32 * 3] = {};

  // Shadow map state.
  ShadowMapState shadowState{};
  bool shadowAvailable = false;

  ShaderProgramHandle shadowDepthShaderHandle{};
  DeviceProgramHandle shadowDepthProgram{};
  ShaderParam shadowLightMvpLoc{};
  ShaderParam shadowModelLoc{};

  // Deferred lighting shadow uniforms.
  ShaderParam dlShadowEnabledLoc{};
  ShaderParam dlShadowAtlasLoc{};
  ShaderParam dlShadowMatrixParam{};        // mat4[kShadowCascadeCount]
  ShaderParam dlCascadeSplitsParam{};       // vec4: split per cascade

  // Spot shadow state.
  SpotShadowState spotShadowState{};
  bool spotShadowAvailable = false;

  ShaderParam dlSpotShadowEnabledLoc{};
  ShaderParam dlSpotShadowAtlasLoc{};
  ShaderParam dlSpotShadowMatrixParam{};    // mat4[kMaxSpotShadowLights]
  ShaderParam dlSpotShadowLightIdxParam{};  // vec4: light index per slot

  // Point shadow state.
  PointShadowState pointShadowState{};
  bool pointShadowAvailable = false;

  ShaderProgramHandle shadowDepthPointShaderHandle{};
  DeviceProgramHandle shadowDepthPointProgram{};
  ShaderParam shadowPointLightMvpLoc{};
  ShaderParam shadowPointModelLoc{};
  ShaderParam shadowPointLightPosLoc{};
  ShaderParam shadowPointFarPlaneLoc{};

  ShaderParam dlPointShadowEnabledLoc{};
  std::array<ShaderParam, kMaxPointShadowLights> dlPointShadowMapLocs{};
  ShaderParam dlPointShadowPosFarParam{};   // vec4[N]: xyz pos, w far
  ShaderParam dlPointShadowLightIdxParam{}; // vec4: light index per slot

  // Auto-exposure state.
  bool autoExposureAvailable = false;

  ShaderProgramHandle luminanceShaderHandle{};
  DeviceProgramHandle luminanceProgram{};
  ShaderParam lumSceneColorLoc{};

  // Temporal adaptation: a 1x1 pass turns the chain's average log
  // luminance into this frame's exposure, written into one of two 1x1
  // targets while the other holds last frame's; tonemap samples the
  // latest. Created and released with the luminance chain.
  ShaderProgramHandle exposureAdaptShaderHandle{};
  DeviceProgramHandle exposureAdaptProgram{};
  ShaderParam adaptLuminanceLoc{};
  ShaderParam adaptPreviousLoc{};
  ShaderParam adaptParamsLoc{};

  // Scene capture render targets (slot i backs capture request i).
  std::array<SceneCaptureTarget, kMaxSceneCaptures> sceneCaptureTargets{};

  // Per-frame tuning knobs, read through handles (see FlushCVars).
  FlushCVars cvars{};
  // r_sky_model parsed once per change: the stamp it was parsed at and the
  // model it named (0 is SkyModel::Hosek, the default).
  std::uint64_t skyModelStamp = 0U;
  SkyModel skyModel{};
  // r_fog_mode and r_fog_color parsed the same way: each string is read
  // under the registry lock only when its stamp moves, so the per-frame
  // fog read takes no lock. Stamp 0 is an unregistered cvar, whose value
  // is the DistanceFogSettings default held here; the backend reset
  // zeroes both stamps, and a cvar reset advances every live stamp, so a
  // cached parse can never outlive the registry it came from.
  std::uint64_t fogModeStamp = 0U;
  DistanceFogMode fogMode = DistanceFogSettings{}.mode;
  std::uint64_t fogColorStamp = 0U;
  math::Vec3 fogColor = DistanceFogSettings{}.color;

  // GPU skinning state: skinned G-buffer and shadow-depth program
  // variants plus the shared bone-palette uniform buffer they sample.
  // lastUploadedBonePalette dedupes uploads within one flush (palette
  // contents are per-frame, so flush start resets it to invalid).
  bool skinningAvailable = false;
  // Palettes upload as plain mat4 arrays (set_param_mat4_array) —
  // per-program uniform state, so each skinned program caches its last
  // palette separately.
  ShaderParam gbufSkinnedBonesParam{};   // mat4[kMaxSkinPaletteJoints]
  ShaderParam shadowSkinnedBonesParam{}; // mat4[kMaxSkinPaletteJoints]
  std::uint32_t lastGbufferBonePalette = 0xFFFFFFFFU;
  std::uint32_t lastShadowBonePalette = 0xFFFFFFFFU;

  ShaderProgramHandle gbufferSkinnedShaderHandle{};
  DeviceProgramHandle gbufferSkinnedProgram{};
  ShaderParam gbufSkinnedModelLoc{};
  ShaderParam gbufSkinnedViewLoc{};
  ShaderParam gbufSkinnedProjectionLoc{};
  ShaderParam gbufSkinnedNormalMatrixLoc{};
  ShaderParam gbufSkinnedUseInstancingLoc{};
  ShaderParam gbufSkinnedTimeLoc{};
  ShaderParam gbufSkinnedAlbedoLoc{};
  ShaderParam gbufSkinnedHasAlbedoTextureLoc{};
  ShaderParam gbufSkinnedAlbedoTextureLoc{};
  ShaderParam gbufSkinnedMetallicLoc{};
  ShaderParam gbufSkinnedRoughnessLoc{};
  ShaderParam gbufSkinnedAOLoc{};
  ShaderParam gbufSkinnedEmissiveLoc{};
  //: texture-backed PBR material slots (skinned G-buffer
  // program). Shares gbuffer.frag with the static program, so the uniform
  // names match; only the cached locations differ per linked program.
  ShaderParam gbufSkinnedHasMetallicRoughnessTextureLoc{};
  ShaderParam gbufSkinnedMetallicRoughnessTextureLoc{};
  ShaderParam gbufSkinnedHasEmissiveTextureLoc{};
  ShaderParam gbufSkinnedEmissiveTextureLoc{};
  ShaderParam gbufSkinnedHasOcclusionTextureLoc{};
  ShaderParam gbufSkinnedOcclusionTextureLoc{};
  ShaderParam gbufSkinnedHasOpacityTextureLoc{};
  ShaderParam gbufSkinnedOpacityTextureLoc{};
  ShaderParam gbufSkinnedAlphaModeLoc{};
  ShaderParam gbufSkinnedAlphaCutoffLoc{};
  ShaderParam gbufSkinnedUvTilingLoc{};
  ShaderParam gbufSkinnedUvOffsetLoc{};
  ShaderProgramHandle shadowDepthSkinnedShaderHandle{};
  DeviceProgramHandle shadowDepthSkinnedProgram{};
  ShaderParam shadowSkinnedLightMvpLoc{};

  // Alpha-mask shadow casters: a mask-mode material with an opacity mask
  // casts through these, discarding where the mask falls below its
  // cutoff; every other caster keeps the empty-fragment programs above.
  MaskedShadowProgram shadowMasked{};
  MaskedShadowProgram shadowSkinnedMasked{};
  MaskedShadowProgram shadowPointMasked{};
  // The skinned masked program keeps its own palette uniform state.
  std::uint32_t lastShadowMaskedBonePalette = 0xFFFFFFFFU;
};

/// Owns renderer state for the default renderer context.
struct RendererContext final {
  CameraState activeCamera{};
  // The Game view size the editor's Game panel set (0 = window size).
  int gameViewWidth = 0;
  int gameViewHeight = 0;
  RendererFrameStats lastFrameStats{};
  TextureHandle activeSkyboxTexture = kInvalidTextureHandle;
  // Empty until set_shader_root_path: EngineConfig::shaderRootPath is the
  // one default, so the renderer keeps no second copy of it.
  char shaderRootPath[260] = {};
  std::array<SceneCaptureRequest, kMaxSceneCaptures> sceneCaptureRequests{};
  std::size_t sceneCaptureRequestCount = 0U;
  std::array<ReflectionProbeRequest, kMaxReflectionProbes>
      reflectionProbeRequests{};
  std::size_t reflectionProbeRequestCount = 0U;
  // Bumped by request_reflection_probe_bake; a probe captured under an
  // older generation is captured again.
  std::uint32_t reflectionProbeBakeGeneration = 0U;
  // Per view: the request index lighting its last flush, -1 for the sky.
  std::array<int, kMaxRenderViews> activeReflectionProbe = [] {
    std::array<int, kMaxRenderViews> none{};
    none.fill(-1);
    return none;
  }();
  std::array<SkinPalette, kMaxSkinPalettes> skinPalettes =
      std::array<SkinPalette, kMaxSkinPalettes>();
  std::size_t skinPaletteCount = 0U;
  /// Programs' declared parameters and materials' parameter blocks.
  ProgramParameterStore programParameters{};
  BackendState backend{};
};

/// Returns the process-wide renderer context the command-buffer API
/// operates on.
RendererContext &renderer_context() noexcept;

/// Returns the backend state owned by the default renderer context.
BackendState &backend_state() noexcept;

/// Resets public renderer state that can otherwise leak between runs.
void reset_renderer_public_state() noexcept;

/// Marks backend initialization as failed while clearing partial state,
/// keeping `reason` as what scene_rendering_failure() reports.
void reset_backend_on_failure(const char *reason) noexcept;

/// Lazily creates every backend GPU resource (shaders and their uniform
/// locations, sky geometry, SSAO sampling data). Returns immediately once
/// initialized, so the frame flush may call it every frame; returns false
/// after recording failure when the device or a required shader is missing.
bool initialize_backend() noexcept;

} // namespace engine::renderer

// Implements the hard-fail backend core initialization: render device,
// shader system, the default/PBR/tonemap programs with their required
// shader parameters, and the fullscreen attribute-less geometry.
#include "command_buffer_flush_internal.h"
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

#include "command_buffer_init_internal.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/vfs.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/post_process_stack.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"

namespace engine::renderer {

namespace {

void resolve_pbr_light_uniforms(BackendState &backend,
                                const RenderDevice *dev) noexcept {
  const DeviceProgramHandle prog = backend.pbrProgram;

  // Flat array vocabulary: packed vec4 element arrays shared by the
  // GLSL and bgfx shader ports, uploaded via set_param_vec4_array.
  backend.pbrDirLightCountLocation =
      dev->shader_param(prog, "u_dirLightCount");
  backend.pbrDirLightDirectionParam =
      dev->shader_param(prog, "u_dirLightDirection");
  backend.pbrDirLightColorParam =
      dev->shader_param(prog, "u_dirLightColorIntensity");
  if (!backend.pbrDirLightDirectionParam.valid() ||
      !backend.pbrDirLightColorParam.valid()) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "PBR shader missing directional light arrays — "
                      "lights will be invisible");
  }

  backend.pbrPointLightCountLocation =
      dev->shader_param(prog, "u_pointLightCount");
  backend.pbrPointLightPosRadiusParam =
      dev->shader_param(prog, "u_pointLightPosRadius");
  backend.pbrPointLightColorParam =
      dev->shader_param(prog, "u_pointLightColorIntensity");
  if (!backend.pbrPointLightPosRadiusParam.valid() ||
      !backend.pbrPointLightColorParam.valid()) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "PBR shader missing point light arrays — lights "
                      "will be invisible");
  }

  backend.pbrSpotLightCountLocation =
      dev->shader_param(prog, "u_spotLightCount");
  backend.pbrSpotLightPosRadiusParam =
      dev->shader_param(prog, "u_spotLightPosRadius");
  backend.pbrSpotLightDirInnerParam =
      dev->shader_param(prog, "u_spotLightDirInner");
  backend.pbrSpotLightColorParam =
      dev->shader_param(prog, "u_spotLightColorIntensity");
  backend.pbrSpotLightParamsParam =
      dev->shader_param(prog, "u_spotLightParams");
}

void resolve_pbr_shadow_uniforms(BackendState &backend,
                                 const RenderDevice *dev) noexcept {
  const DeviceProgramHandle prog = backend.pbrProgram;
  char name[64] = {};

  backend.pbrShadowEnabledLoc = dev->shader_param(prog, "uShadowEnabled");
  backend.pbrShadowAtlasLoc = dev->shader_param(prog, "uShadowAtlas");
  backend.pbrShadowMatrixParam = dev->shader_param(prog, "uShadowMatrix");
  backend.pbrCascadeSplitsParam = dev->shader_param(prog, "uCascadeSplits");

  backend.pbrSpotShadowEnabledLoc =
      dev->shader_param(prog, "uSpotShadowEnabled");
  backend.pbrSpotShadowAtlasLoc = dev->shader_param(prog, "uSpotShadowAtlas");
  backend.pbrSpotShadowMatrixParam =
      dev->shader_param(prog, "uSpotShadowMatrix");
  backend.pbrSpotShadowLightIdxParam =
      dev->shader_param(prog, "uSpotShadowLightIdxVec");

  backend.pbrPointShadowEnabledLoc =
      dev->shader_param(prog, "uPointShadowEnabled");
  for (std::size_t i = 0U; i < kMaxPointShadowLights; ++i) {
    std::snprintf(name, sizeof(name), "uPointShadowMap%zu", i);
    backend.pbrPointShadowMapLocs[i] = dev->shader_param(prog, name);
  }
  backend.pbrPointShadowPosFarParam =
      dev->shader_param(prog, "uPointShadowPosFar");
  backend.pbrPointShadowLightIdxParam =
      dev->shader_param(prog, "uPointShadowLightIdxVec");
}

} // namespace

bool resolve_default_program_state(BackendState &backend,
                                   const RenderDevice *dev) noexcept {
  static_cast<void>(dev);
  backend.defaultProgram = shader_device_program(backend.defaultShaderHandle);
  return backend.defaultProgram != kInvalidDeviceProgram;
}

// REQUIRED: transforms, instancing switch, core material color/opacity,
// and the camera position the specular terms need. OPTIONAL: textures
// (flat-color fallback via u_hasAlbedoTexture=0), material tuning, time/
// foliage animation, fog (uFogMode=0 disables), lights (warned per slot),
// IBL and every shadow family (their enable flags default to off).
bool resolve_pbr_program_state(BackendState &backend,
                               const RenderDevice *dev) noexcept {
  backend.pbrProgram = shader_device_program(backend.pbrShaderHandle);
  const DeviceProgramHandle pbrProgram = backend.pbrProgram;
  if (pbrProgram == kInvalidDeviceProgram) {
    return false;
  }

  bool ok = true;
  backend.pbrModelLocation =
      // u_modelMatrix, not u_model: bgfx reserves u_model as a
      // predefined uniform, so the shared pbr vocabulary avoids it.
      required_param(&ok, dev, pbrProgram, "u_modelMatrix");
  backend.pbrMvpLocation = required_param(&ok, dev, pbrProgram, "u_mvp");
  backend.pbrNormalMatrixLocation =
      required_param(&ok, dev, pbrProgram, "u_normalMatrix");
  backend.pbrAlbedoLocation =
      required_param(&ok, dev, pbrProgram, "u_albedo");
  backend.pbrRoughnessLocation =
      dev->shader_param(pbrProgram, "u_roughness");
  backend.pbrMetallicLocation = dev->shader_param(pbrProgram, "u_metallic");
  backend.pbrTimeLocation = dev->shader_param(pbrProgram, "u_time");
  backend.pbrCameraPosLocation =
      required_param(&ok, dev, pbrProgram, "u_cameraPos");
  backend.pbrCameraForwardOrthoLocation =
      dev->shader_param(pbrProgram, "u_cameraForwardOrtho");
  backend.pbrHasAlbedoTextureLocation =
      dev->shader_param(pbrProgram, "u_hasAlbedoTexture");
  backend.pbrAlbedoMapLocation =
      dev->shader_param(pbrProgram, "u_albedoMap");
  backend.pbrOpacityLocation =
      required_param(&ok, dev, pbrProgram, "u_opacity");
  //: texture-backed PBR material slots — all optional, same
  // fallback contract as u_hasAlbedoTexture above.
  backend.pbrEmissiveLocation = dev->shader_param(pbrProgram, "u_emissive");
  backend.pbrHasMetallicRoughnessTextureLocation =
      dev->shader_param(pbrProgram, "u_hasMetallicRoughnessTexture");
  backend.pbrMetallicRoughnessMapLocation =
      dev->shader_param(pbrProgram, "u_metallicRoughnessMap");
  backend.pbrHasEmissiveTextureLocation =
      dev->shader_param(pbrProgram, "u_hasEmissiveTexture");
  backend.pbrEmissiveMapLocation =
      dev->shader_param(pbrProgram, "u_emissiveMap");
  backend.pbrHasOcclusionTextureLocation =
      dev->shader_param(pbrProgram, "u_hasOcclusionTexture");
  backend.pbrOcclusionMapLocation =
      dev->shader_param(pbrProgram, "u_occlusionMap");
  backend.pbrHasOpacityTextureLocation =
      dev->shader_param(pbrProgram, "u_hasOpacityTexture");
  backend.pbrOpacityMapLocation =
      dev->shader_param(pbrProgram, "u_opacityMap");
  backend.pbrAlphaModeLocation =
      dev->shader_param(pbrProgram, "u_alphaMode");
  backend.pbrAlphaCutoffLocation =
      dev->shader_param(pbrProgram, "u_alphaCutoff");
  backend.pbrUvTilingLocation = dev->shader_param(pbrProgram, "u_uvTiling");
  backend.pbrUvOffsetLocation = dev->shader_param(pbrProgram, "u_uvOffset");
  // Optional: only the shadow cascade selection reads the view matrix,
  // and the bgfx pbr port omits shadow sampling until the shadows unit
  // fits the sampler budget.
  backend.pbrViewLocation = dev->shader_param(pbrProgram, "u_viewMatrix");
  backend.pbrViewProjectionLocation =
      required_param(&ok, dev, pbrProgram, "u_viewProjection");
  // Optional: the bgfx pbr port has no runtime instancing toggle (its
  // instanced foliage path lands with the deferred/instancing unit).
  backend.pbrUseInstancingLocation =
      dev->shader_param(pbrProgram, "uUseInstancing");
  backend.pbrIblEnabledLoc = dev->shader_param(pbrProgram, "uIblEnabled");
  backend.pbrIrradianceMapLoc =
      dev->shader_param(pbrProgram, "uIrradianceMap");
  backend.pbrPrefilteredMapLoc =
      dev->shader_param(pbrProgram, "uPrefilteredMap");
  backend.pbrBrdfLutLoc = dev->shader_param(pbrProgram, "uBrdfLut");
  backend.pbrPrefilteredMipsLoc =
      dev->shader_param(pbrProgram, "uPrefilteredMips");
  backend.pbrProbeBoxMinLoc = dev->shader_param(pbrProgram, "uProbeBoxMin");
  backend.pbrProbeBoxMaxLoc = dev->shader_param(pbrProgram, "uProbeBoxMax");
  backend.pbrProbeCenterLoc = dev->shader_param(pbrProgram, "uProbeCenter");
  backend.pbrFoliageWindStrengthLocation =
      dev->shader_param(pbrProgram, "uFoliageWindStrength");
  backend.pbrFoliageWindFrequencyLocation =
      dev->shader_param(pbrProgram, "uFoliageWindFrequency");
  backend.pbrFoliagePhaseLocation =
      dev->shader_param(pbrProgram, "uFoliagePhase");
  backend.pbrFogModeLocation = dev->shader_param(pbrProgram, "uFogMode");
  backend.pbrFogStartLocation = dev->shader_param(pbrProgram, "uFogStart");
  backend.pbrFogEndLocation = dev->shader_param(pbrProgram, "uFogEnd");
  backend.pbrFogDensityLocation =
      dev->shader_param(pbrProgram, "uFogDensity");
  backend.pbrFogColorLocation = dev->shader_param(pbrProgram, "uFogColor");
  backend.pbrHeightFogEnabledLocation =
      dev->shader_param(pbrProgram, "uHeightFogEnabled");
  backend.pbrHeightFogBaseHeightLocation =
      dev->shader_param(pbrProgram, "uHeightFogBaseHeight");
  backend.pbrHeightFogDensityLocation =
      dev->shader_param(pbrProgram, "uHeightFogDensity");
  backend.pbrHeightFogFalloffLocation =
      dev->shader_param(pbrProgram, "uHeightFogFalloff");
  backend.pbrHeightFogStepCountLocation =
      dev->shader_param(pbrProgram, "uHeightFogStepCount");

  resolve_pbr_light_uniforms(backend, dev);
  resolve_pbr_shadow_uniforms(backend, dev);

  return ok;
}

// REQUIRED: the scene-color sampler and exposure (a dropped u_exposure
// upload reads as 0 and blacks the frame). OPTIONAL: the operator
// (0 = Reinhard is valid), the bloom-composite trio, which
// u_bloomEnabled=0 keeps inert, and the adapted-exposure pair, which
// u_autoExposure=0 keeps inert and without which auto exposure is off.
bool resolve_tonemap_program_state(BackendState &backend,
                                   const RenderDevice *dev) noexcept {
  backend.tonemapProgram = shader_device_program(backend.tonemapShaderHandle);
  const DeviceProgramHandle tonemapProgram = backend.tonemapProgram;
  if (tonemapProgram == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  backend.tonemapSceneColorLocation =
      required_param(&ok, dev, tonemapProgram, "u_sceneColor");
  backend.tonemapExposureLocation =
      required_param(&ok, dev, tonemapProgram, "u_exposure");
  backend.tonemapOperatorLocation =
      dev->shader_param(tonemapProgram, "u_tonemapOperator");
  backend.tonemapBloomTextureLoc =
      dev->shader_param(tonemapProgram, "u_bloomTexture");
  backend.tonemapBloomIntensityLoc =
      dev->shader_param(tonemapProgram, "u_bloomIntensity");
  backend.tonemapBloomEnabledLoc =
      dev->shader_param(tonemapProgram, "u_bloomEnabled");
  backend.tonemapExposureTextureLoc =
      dev->shader_param(tonemapProgram, "u_exposureTexture");
  backend.tonemapAutoExposureLoc =
      dev->shader_param(tonemapProgram, "u_autoExposure");
  backend.tonemapGradingLoc = dev->shader_param(tonemapProgram, "u_grading");
  backend.tonemapGradingLutLoc =
      dev->shader_param(tonemapProgram, "u_gradingLut");
  return ok;
}

/// Releases the render device on a backend-init failure only when that
/// initialization opened it. A device bootstrap opened for a windowed run
/// already carries the editor overlay's device objects; tearing it down
/// from under them left the overlay submitting to a bgfx that was gone.
/// The device then stays up for its owner, which releases it in
/// shutdown_renderer.
void release_device_if_opened(bool backendOpenedDevice) noexcept {
  if (backendOpenedDevice) {
    shutdown_render_device();
  }
}

ShadingProgramRegistration
register_shading_program(BackendState &backend, std::uint8_t programId,
                         ShaderProgramHandle handle) noexcept {
  // A program past the key's reach cannot be drawn: the sort key has no
  // room to name it, so an entry for it would either be unreachable or,
  // if anything masked the id into range, would answer for whoever owns
  // that range. Refusing here is the last point where the caller still
  // knows which program it was.
  if (!shading_program_id_is_addressable(programId)) {
    return ShadingProgramRegistration::NotAddressable;
  }
  // An invalid handle would store as an empty entry, which already means
  // "nothing registered here". Storing one would claim the id while
  // reading as unclaimed, so the refresh below would skip it and a later
  // registration could not be told from a first one.
  if (handle == kInvalidShaderProgram) {
    return ShadingProgramRegistration::ProgramUnavailable;
  }
  const std::size_t slot = static_cast<std::size_t>(programId);
  backend.shadingProgramShaderHandles[slot] = handle;
  backend.shadingPrograms[slot] = shader_device_program(handle);
  return ShadingProgramRegistration::Registered;
}

ShadingProgramRegistration
register_skinned_shading_program(BackendState &backend, std::uint8_t programId,
                                 ShaderProgramHandle handle) noexcept {
  if (!shading_program_id_is_addressable(programId)) {
    return ShadingProgramRegistration::NotAddressable;
  }
  if (handle == kInvalidShaderProgram) {
    return ShadingProgramRegistration::ProgramUnavailable;
  }
  const std::size_t slot = static_cast<std::size_t>(programId);
  backend.shadingSkinnedShaderHandles[slot] = handle;
  backend.shadingSkinnedPrograms[slot] = shader_device_program(handle);
  return ShadingProgramRegistration::Registered;
}

void refresh_shading_programs(BackendState &backend) noexcept {
  // A reload destroys the device program behind a handle and links a new
  // one, so every cached device program is re-read from its handle. The
  // handles stored beside the programs exist for exactly this: without
  // it a recook leaves the flush binding programs the shader system has
  // destroyed, and because all three shipped variants cook from one
  // source, a single edit stales every forward draw in the frame rather
  // than one model's.
  for (std::size_t slot = 0U; slot < kMaxShadingPrograms; ++slot) {
    const ShaderProgramHandle handle =
        backend.shadingProgramShaderHandles[slot];
    if (handle == kInvalidShaderProgram) {
      continue;
    }
    // A reload that failed keeps the old program, so this reads the same
    // value back; a handle whose entry is gone reads invalid, and the
    // draws naming it fall back with the rest rather than binding a dead
    // program.
    backend.shadingPrograms[slot] = shader_device_program(handle);
  }
  for (std::size_t slot = 0U; slot < kMaxShadingPrograms; ++slot) {
    const ShaderProgramHandle handle =
        backend.shadingSkinnedShaderHandles[slot];
    if (handle != kInvalidShaderProgram) {
      backend.shadingSkinnedPrograms[slot] = shader_device_program(handle);
    }
  }
}

/// Why scene rendering is unavailable when the engine's `what` shader
/// program did not load, written into `out`. Nearly always a missing or
/// incomplete cook, so it names the folder the cooked binaries were read
/// from and the targets that write it. Called while the device is still
/// open, for its cooked-program profile.
void describe_shader_failure(const char *what, char *out,
                             std::size_t capacity) noexcept {
  const RenderDevice *dev = render_device();
  const char *profile =
      ((dev != nullptr) && (dev->cooked_program_profile != nullptr))
          ? dev->cooked_program_profile()
          : "unknown";
  const char *root = renderer_context().shaderRootPath;
  char osRoot[512] = {};
  if (!core::vfs_resolve_os_path(root, osRoot, sizeof(osRoot))) {
    static_cast<void>(std::snprintf(osRoot, sizeof(osRoot), "%s", root));
  }
  static_cast<void>(std::snprintf(
      out, capacity,
      "the engine's %s shader program did not load: its cooked binaries "
      "for the '%s' profile are missing or unreadable under "
      "%s/bgfx/cooked. Building engine_editor_app, engine_player or "
      "bgfx_shader_cook cooks them",
      what, profile, osRoot));
}

bool init_backend_core(BackendState &backend) noexcept {
  const bool backendOpenedDevice = (render_device() == nullptr);
  if (!initialize_render_device()) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to initialize render device");
    reset_backend_on_failure("the render device did not initialize");
    return false;
  }

  if (!initialize_shader_system()) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to initialize shader system");
    release_device_if_opened(backendOpenedDevice);
    reset_backend_on_failure("the shader system did not initialize");
    return false;
  }

  const RenderDevice *dev = render_device();

  // Load default fallback shader.
  const ShaderProgramHandle defaultShaderHandle = load_configured_shader_program(
      "default.vert", "default.frag");
  if (defaultShaderHandle == kInvalidShaderProgram) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to load default shader program");
    char reason[640] = {};
    describe_shader_failure("default", reason, sizeof(reason));
    shutdown_shader_system();
    release_device_if_opened(backendOpenedDevice);
    reset_backend_on_failure(reason);
    return false;
  }

  backend.defaultShaderHandle = defaultShaderHandle;
  if (!resolve_default_program_state(backend, dev)) {
    destroy_shader_program(defaultShaderHandle);
    shutdown_shader_system();
    release_device_if_opened(backendOpenedDevice);
    reset_backend_on_failure("the default shader program lacks uniforms the "
                             "renderer needs; recook the engine's shaders");
    return false;
  }

  // Load PBR shader. The PBR_FULL variant carries forward shadow and
  // IBL sampling on the shared unit map (tops out at kIblBrdfLutUnit,
  // 15), so any 16-unit device — WebGL2's
  // floor included — selects it; a rarer device under that budget
  // takes the reduced default, whose shadow=1 / constant-ambient paths
  // stay correct. The cook produces both variants from one source, so
  // the choice is a program selection, not a separate shader.
  const bool forwardFullSamplers =
      dev->caps.maxTextureSamplers >
      static_cast<std::uint16_t>(kIblBrdfLutUnit);
  const ShaderDefine pbrFullDefine{"PBR_FULL", "1"};
  const ShaderProgramHandle pbrShaderHandle =
      forwardFullSamplers
          ? load_configured_shader_variant("pbr.vert", "pbr.frag",
                                           &pbrFullDefine, 1U)
          : load_configured_shader_program("pbr.vert", "pbr.frag");
  if (pbrShaderHandle == kInvalidShaderProgram) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to load PBR shader program");
    char reason[640] = {};
    describe_shader_failure("PBR", reason, sizeof(reason));
    destroy_shader_program(defaultShaderHandle);
    shutdown_shader_system();
    release_device_if_opened(backendOpenedDevice);
    reset_backend_on_failure(reason);
    return false;
  }

  backend.pbrShaderHandle = pbrShaderHandle;
  if (!resolve_pbr_program_state(backend, dev)) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to locate required PBR shader uniforms");
    destroy_shader_program(pbrShaderHandle);
    destroy_shader_program(defaultShaderHandle);
    shutdown_shader_system();
    release_device_if_opened(backendOpenedDevice);
    reset_backend_on_failure("the PBR shader program lacks uniforms the "
                             "renderer needs; recook the engine's shaders");
    return false;
  }

  // One forward program per shading model, from the same source cooked
  // with that model's define. Soft-fail per model: a model whose program
  // does not load leaves its slot invalid, and the flush draws it with
  // the physically-based program and says so once, which is strictly
  // better than refusing to start over an effect shader.
  //
  // The define set is the PBR program's plus the model's, so the cooked
  // variant the manifest lists is exactly the one requested. That
  // matters because a missing stage variant falls back to the stage's
  // default binary in silence: asking for a set the manifest does not
  // cook would shade that model as physically based while the engine
  // believed otherwise.
  if (register_shading_program(backend, shading_program_id(ShadingModel::Pbr),
                               pbrShaderHandle) !=
      ShadingProgramRegistration::Registered) {
    // Unreachable as written: the handle linked above and the id is the
    // first of the addressable range. Reported rather than ignored
    // because a build where it stops holding would otherwise draw every
    // surface through the fallback and say nothing.
    core::log_message(core::LogLevel::Error, "renderer",
                      "the physically-based shading program did not register");
  }
  {
    struct ModelVariant final {
      ShadingModel model;
      const char *define;
      const char *name;
    };
    const ModelVariant kModelVariants[] = {
        {ShadingModel::Toon, "ENGINE_SHADING_TOON", "toon"},
        {ShadingModel::Unlit, "ENGINE_SHADING_UNLIT", "unlit"}};
    for (const ModelVariant &variant : kModelVariants) {
      const ShaderDefine defines[2] = {{variant.define, "1"},
                                       {"PBR_FULL", "1"}};
      const std::size_t defineCount = forwardFullSamplers ? 2U : 1U;
      const ShaderProgramHandle handle = load_configured_shader_variant(
          "pbr.vert", "pbr.frag", defines, defineCount);
      // A preset's program id is its enumerator, so the id a document
      // resolves to and the id the program registers under are the same
      // value by construction rather than by two matching casts.
      const ShadingProgramRegistration registered = register_shading_program(
          backend, shading_program_id(variant.model), handle);
      if (registered != ShadingProgramRegistration::Registered) {
        char message[192] = {};
        std::snprintf(message, sizeof(message),
                      "the %s shading program is not drawable (%s); those "
                      "materials draw as physically based",
                      variant.name,
                      (registered ==
                       ShadingProgramRegistration::NotAddressable)
                          ? "its id is past what a draw key can name"
                          : "it did not load");
        core::log_message(core::LogLevel::Warning, "renderer", message);
      }
    }
  }

  // Instanced forward sibling (soft-fail: batches fall back to
  // per-command draws). The cooked vertex shaders carry no runtime
  // instancing toggle, so instanced batches bind this program instead;
  // its uniforms resolve through the backend's global-by-name registry,
  // so no separate parameter family exists.
  if (!backend.pbrUseInstancingLocation.valid() && dev->caps.instancing) {
    const ShaderDefine instancedDefines[2] = {{"INSTANCED", "1"},
                                              {"PBR_FULL", "1"}};
    const std::size_t instancedDefineCount = forwardFullSamplers ? 2U : 1U;
    const ShaderProgramHandle instanced = load_configured_shader_variant(
        "pbr.vert", "pbr.frag", instancedDefines, instancedDefineCount);
    if (instanced != kInvalidShaderProgram) {
      backend.pbrInstancedShaderHandle = instanced;
      backend.pbrInstancedProgram = shader_device_program(instanced);
    } else {
      core::log_message(core::LogLevel::Info, "renderer",
                        "instanced PBR program unavailable — batches "
                        "draw per command");
    }
  }

  // Skinned siblings, one per shading model (soft-fail: that model's
  // skinned meshes draw in bind pose, said once). Skinning belongs to the
  // mesh, not to the render path: a Toon, Unlit or transparent skinned
  // surface, and every skinned surface on a device without the deferred
  // path, draws forward, so the forward programs carry the same
  // linear-blend skinning the G-buffer and shadow programs do. Each
  // requests exactly its model's define set plus SKINNED, which the
  // manifest cooks for both stages, so no stage falls back to an unposed
  // or differently shaded default.
  if (dev->set_param_mat4_array != nullptr) {
    struct SkinnedVariant final {
      ShadingModel model;
      const char *define;
      const char *name;
    };
    const SkinnedVariant kSkinnedVariants[] = {
        {ShadingModel::Pbr, nullptr, "physically-based"},
        {ShadingModel::Toon, "ENGINE_SHADING_TOON", "toon"},
        {ShadingModel::Unlit, "ENGINE_SHADING_UNLIT", "unlit"}};
    for (const SkinnedVariant &variant : kSkinnedVariants) {
      ShaderDefine defines[3] = {};
      std::size_t defineCount = 0U;
      defines[defineCount++] = ShaderDefine{"SKINNED", "1"};
      if (variant.define != nullptr) {
        defines[defineCount++] = ShaderDefine{variant.define, "1"};
      }
      if (forwardFullSamplers) {
        defines[defineCount++] = ShaderDefine{"PBR_FULL", "1"};
      }
      const ShaderProgramHandle handle = load_configured_shader_variant(
          "pbr.vert", "pbr.frag", defines, defineCount);
      if (register_skinned_shading_program(
              backend, shading_program_id(variant.model), handle) !=
          ShadingProgramRegistration::Registered) {
        char message[160] = {};
        std::snprintf(message, sizeof(message),
                      "the skinned %s forward program did not load; those "
                      "skinned meshes draw in bind pose",
                      variant.name);
        core::log_message(core::LogLevel::Warning, "renderer", message);
        continue;
      }
      if (!backend.forwardBonesParam.valid()) {
        backend.forwardBonesParam = dev->shader_param(
            backend.shadingSkinnedPrograms[shading_program_id(variant.model)],
            "u_bones");
      }
    }
  }

  // Load tonemap shader.
  const ShaderProgramHandle tonemapShaderHandle = load_configured_shader_program(
      "fullscreen.vert", "tonemap.frag");
  if (tonemapShaderHandle == kInvalidShaderProgram) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to load tonemap shader program");
    char reason[640] = {};
    describe_shader_failure("tonemap", reason, sizeof(reason));
    destroy_shader_program(pbrShaderHandle);
    destroy_shader_program(defaultShaderHandle);
    shutdown_shader_system();
    release_device_if_opened(backendOpenedDevice);
    reset_backend_on_failure(reason);
    return false;
  }

  backend.tonemapShaderHandle = tonemapShaderHandle;
  if (!resolve_tonemap_program_state(backend, dev)) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to locate required tonemap shader uniforms");
    destroy_shader_program(tonemapShaderHandle);
    destroy_shader_program(pbrShaderHandle);
    destroy_shader_program(defaultShaderHandle);
    shutdown_shader_system();
    release_device_if_opened(backendOpenedDevice);
    reset_backend_on_failure("the tonemap shader program lacks uniforms the "
                             "renderer needs; recook the engine's shaders");
    return false;
  }

  core::cvar_register_int(
      "r_tonemap_operator", 1,
      "Tonemap operator (0=Reinhard, 1=ACES, 2=Uncharted2, 3=Neutral)");

  // Attribute-less geometry for fullscreen triangles: the backend
  // supplies the three-vertex stream the fullscreen vertex shader reads.
  backend.emptyGeometry = (dev->create_geometry != nullptr)
                              ? dev->create_geometry(GeometryDesc{})
                              : kInvalidDeviceGeometry;
  if (backend.emptyGeometry == kInvalidDeviceGeometry) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to create fullscreen-pass geometry");
    destroy_shader_program(tonemapShaderHandle);
    destroy_shader_program(pbrShaderHandle);
    destroy_shader_program(defaultShaderHandle);
    shutdown_shader_system();
    release_device_if_opened(backendOpenedDevice);
    reset_backend_on_failure(
        "the render device could not create the fullscreen-pass geometry");
    return false;
  }

  // Fallback textures for disabled sampler slots (soft-fail: without
  // them, Vulkan-family backends render undefined output whenever a
  // declared shadow/IBL sampler has no live texture).
  {
    const std::uint8_t whiteTexel[4] = {255U, 255U, 255U, 255U};
    TextureDesc fallback2D{};
    fallback2D.width = 1;
    fallback2D.height = 1;
    fallback2D.pixels = whiteTexel;
    backend.fallbackTexture2D = dev->create_texture(fallback2D);

    const void *facePixels[6] = {whiteTexel, whiteTexel, whiteTexel,
                                 whiteTexel, whiteTexel, whiteTexel};
    TextureDesc fallbackCube{};
    fallbackCube.kind = TextureKind::Cube;
    fallbackCube.width = 1;
    fallbackCube.height = 1;
    fallbackCube.facePixels = facePixels;
    backend.fallbackCubemap = dev->create_texture(fallbackCube);

    if ((backend.fallbackTexture2D == kInvalidDeviceTexture) ||
        (backend.fallbackCubemap == kInvalidDeviceTexture)) {
      core::log_message(core::LogLevel::Warning, "renderer",
                        "fallback sampler textures unavailable — disabled "
                        "shadow/IBL slots may render undefined on "
                        "Vulkan-family backends");
    }
  }
  return true;
}

} // namespace engine::renderer

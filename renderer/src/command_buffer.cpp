// Implements command buffer behavior for the Engine renderer system.

#include "engine/renderer/command_buffer.h"
#include "command_buffer_capture.h"
#include "command_buffer_context.h"
#include "command_buffer_ibl.h"
#include "command_buffer_math.h"
#include "command_buffer_post_resources.h"
#include "command_buffer_reflection_probes.h"
#include "command_buffer_sky.h"
#include "particle_pass.h"
#include "dof_pass.h"
#include "motion_blur_pass.h"
#include "taa_pass.h"
#include "velocity_pass.h"
#include "renderer_lifetime_latch.h"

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
#include "shadow_masked_programs.h"

namespace engine::renderer {

namespace {

/// Latched by shutdown_renderer and cleared by initialize_renderer, so a
/// shut-down module is distinguishable from one that has never started.

/// Builds a configured shader path from a shader file name.
bool make_shader_path(const char *fileName, char *outPath,
                      std::size_t outCapacity) noexcept {
  if ((fileName == nullptr) || (outPath == nullptr) || (outCapacity == 0U) ||
      (renderer_context().shaderRootPath[0] == '\0')) {
    return false;
  }
  const int written =
      std::snprintf(outPath, outCapacity, "%s/%s",
                    renderer_context().shaderRootPath, fileName);
  return (written > 0) &&
         (static_cast<std::size_t>(written) < outCapacity);
}


} // namespace

/// Loads a shader program from the configured shader root.
ShaderProgramHandle load_configured_shader_program(
    const char *vertexShader, const char *fragmentShader) noexcept {
  char vertexPath[512]{};
  char fragmentPath[512]{};
  if (!make_shader_path(vertexShader, vertexPath, sizeof(vertexPath)) ||
      !make_shader_path(fragmentShader, fragmentPath, sizeof(fragmentPath))) {
    return ShaderProgramHandle{};
  }
  return load_shader_program(vertexPath, fragmentPath);
}

/// Loads a shader-pair variant from the configured shader root with the
/// given preprocessor defines.
ShaderProgramHandle load_configured_shader_variant(
    const char *vertexShader, const char *fragmentShader,
    const ShaderDefine *defines, std::size_t defineCount) noexcept {
  char vertexPath[512]{};
  char fragmentPath[512]{};
  if (!make_shader_path(vertexShader, vertexPath, sizeof(vertexPath)) ||
      !make_shader_path(fragmentShader, fragmentPath, sizeof(fragmentPath))) {
    return ShaderProgramHandle{};
  }
  ShaderVariantDesc desc{};
  desc.vertPath = vertexPath;
  desc.fragPath = fragmentPath;
  desc.defines = defines;
  desc.defineCount = defineCount;
  return load_shader_variant(desc);
}

/// Initializes the render backend once: the hard-fail core first, then the
/// soft-fail environment, lighting, and post groups whose availability
/// flags gate their passes.
bool initialize_backend() noexcept {
  // Checked before the resource flags: while the module is shut down its
  // backend state says nothing, and lazily rebuilding it here is the
  // resurrection the latch exists to refuse.
  if (renderer_work_refused(
          "renderer work issued after shutdown_renderer; "
          "ignored rather than re-initializing the backend")) {
    return false;
  }

  BackendState &backend = backend_state();
  if (backend.initialized) {
    return true;
  }
  if (backend.failed) {
    return false;
  }

  if (!init_backend_core(backend)) {
    return false;
  }

  const RenderDevice *dev = render_device();
  init_backend_environment(backend, dev);
  init_backend_lighting(backend, dev);
  init_backend_post(backend, dev);

  backend.programCacheEpoch = shader_reload_epoch();
  backend.initialized = true;
  return true;
}

namespace {

/// Recomputes one family's availability from this reload's reflection
/// result and its (reload-invariant) resource readiness, logging only on
/// transitions so a broken edit warns once and a corrected reload
/// restores the feature.
void recompute_availability(bool *availability, bool reflectionOk,
                            bool resourcesReady, const char *familyName) {
  const bool nowAvailable = reflectionOk && resourcesReady;
  if (*availability && !nowAvailable) {
    char message[128] = {};
    std::snprintf(message, sizeof(message),
                  "%s lost required state on shader reload — disabled",
                  familyName);
    core::log_message(core::LogLevel::Warning, "renderer", message);
  } else if (!*availability && nowAvailable) {
    char message[128] = {};
    std::snprintf(message, sizeof(message),
                  "%s restored by shader reload — re-enabled", familyName);
    core::log_message(core::LogLevel::Info, "renderer", message);
  }
  *availability = nowAvailable;
}

/// The sky and environment families: each sky model, and the IBL bakes
/// that run on the sky's cube geometry.
void refresh_sky_program_state(BackendState &backend,
                               const RenderDevice *dev) noexcept {
  const bool skyGeometryReady =
      backend.skyboxGeometry != kInvalidDeviceGeometry;
  recompute_availability(
      &backend.skyboxAvailable,
      (backend.skyboxShaderHandle != kInvalidShaderProgram) &&
          resolve_skybox_program_state(backend, dev),
      skyGeometryReady, "skybox");
  recompute_availability(
      &backend.preethamSkyAvailable,
      (backend.preethamSkyShaderHandle != kInvalidShaderProgram) &&
          resolve_preetham_sky_program_state(backend, dev),
      skyGeometryReady, "Preetham sky");
  recompute_availability(
      &backend.hosekSkyAvailable,
      (backend.hosekSkyShaderHandle != kInvalidShaderProgram) &&
          resolve_hosek_sky_program_state(backend, dev),
      skyGeometryReady, "procedural sky");
  recompute_availability(
      &backend.environmentPrefilterAvailable,
      (backend.environmentPrefilterShaderHandle != kInvalidShaderProgram) &&
          resolve_environment_prefilter_program_state(backend, dev),
      skyGeometryReady, "IBL prefilter");
  recompute_availability(
      &backend.environmentIrradianceAvailable,
      (backend.environmentIrradianceShaderHandle != kInvalidShaderProgram) &&
          resolve_environment_irradiance_program_state(backend, dev),
      skyGeometryReady, "IBL irradiance");
  recompute_availability(
      &backend.environmentBrdfLutAvailable,
      (backend.environmentBrdfLutShaderHandle != kInvalidShaderProgram) &&
          resolve_environment_brdf_lut_program_state(backend, dev),
      true, "BRDF LUT");
}

/// The post chain's families after a shader reload: FXAA, the player-mode
/// present, bloom, SSAO, particles, temporal AA, depth of field, the debug
/// lines and auto exposure, each recomputing its availability as
/// refresh_backend_program_state's other families do.
void refresh_post_program_state(BackendState &backend,
                                const RenderDevice *dev) noexcept {
  if ((backend.fxaaShaderHandle != kInvalidShaderProgram) &&
      !resolve_fxaa_program_state(backend, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "FXAA lost required uniforms on shader reload — "
                      "disabled");
  }
  if ((backend.presentBlitShaderHandle != kInvalidShaderProgram) &&
      !resolve_present_blit_program_state(backend, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "present blit lost required uniforms on shader "
                      "reload — player-mode present disabled");
  }
  if (!resolve_bloom_program_state(backend, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "bloom lost required state on shader reload — "
                      "disabled");
  }
  recompute_availability(&backend.ssaoAvailable,
                         resolve_ssao_program_state(backend, dev),
                         backend.ssaoNoiseTexture != kInvalidDeviceTexture,
                         "SSAO");
  recompute_availability(&backend.particles.available,
                         resolve_particle_pass_program(backend.particles, dev),
                         particle_pass_resources_ready(backend.particles),
                         "particles");
  recompute_availability(&backend.taa.available,
                         (backend.taa.shader != kInvalidShaderProgram) &&
                             resolve_taa_pass_program(backend.taa, dev),
                         true, "temporal AA");
  recompute_availability(&backend.dof.available,
                         resolve_dof_pass_programs(backend.dof, dev), true,
                         "depth of field");
  recompute_availability(&backend.velocity.available,
                         resolve_velocity_pass_programs(backend.velocity, dev),
                         true, "velocity");
  recompute_availability(
      &backend.motionBlur.available,
      resolve_motion_blur_pass_programs(backend.motionBlur, dev), true,
      "motion blur");
  recompute_availability(
      &backend.debugLineAvailable,
      (backend.debugLineShaderHandle != kInvalidShaderProgram) &&
          resolve_debug_line_program_state(backend, dev),
      (backend.debugLineGeometry != kInvalidDeviceGeometry) &&
          (backend.debugLineVbo != kInvalidDeviceBuffer),
      "debug lines");
  recompute_availability(
      &backend.autoExposureAvailable,
      (backend.luminanceShaderHandle != kInvalidShaderProgram) &&
          (backend.exposureAdaptShaderHandle != kInvalidShaderProgram) &&
          resolve_luminance_program_state(backend, dev),
      true, "auto exposure");
}

} // namespace

void refresh_backend_program_state(BackendState &backend,
                                   const RenderDevice *dev) noexcept {
  if (dev == nullptr) {
    return;
  }

  static_cast<void>(resolve_default_program_state(backend, dev));
  // Every registered shading program, including the physically-based one
  // the table holds a second reference to: the flush binds through the
  // table, so refreshing pbrProgram below without refreshing the table
  // leaves the bind reading a program the reload destroyed.
  refresh_shading_programs(backend);
  // Instanced siblings cache no parameters (global-registry tokens);
  // refresh only re-reads their device programs.
  backend.pbrInstancedProgram =
      shader_device_program(backend.pbrInstancedShaderHandle);
  backend.gbufferInstancedProgram =
      shader_device_program(backend.gbufferInstancedShaderHandle);
  backend.depthCopyProgram =
      shader_device_program(backend.depthCopyShaderHandle);
  if ((backend.depthCopyProgram != kInvalidDeviceProgram) &&
      (dev->shader_param != nullptr)) {
    backend.depthCopyDepthLoc =
        dev->shader_param(backend.depthCopyProgram, "uDepth");
  }
  if (!resolve_pbr_program_state(backend, dev)) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "required PBR uniforms missing after shader reload");
  }
  if (!resolve_tonemap_program_state(backend, dev)) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "required tonemap uniforms missing after shader reload");
  }

  // Every family recomputes availability from scratch: reflection is
  // re-evaluated on each reload while resource readiness (geometry,
  // FBOs, UBOs) is reload-invariant, so a corrected shader re-enables
  // its feature instead of latching it off.
  refresh_sky_program_state(backend, dev);

  const bool gbufferOk =
      (backend.gbufferShaderHandle != kInvalidShaderProgram) &&
      resolve_gbuffer_program_state(backend, dev);
  const bool deferredLightOk =
      (backend.deferredLightShaderHandle != kInvalidShaderProgram) &&
      resolve_deferred_light_program_state(backend, dev);
  recompute_availability(&backend.deferredAvailable,
                         gbufferOk && deferredLightOk, true,
                         "deferred path");
  // Program-gated families (no availability flag): their resolvers zero
  // the cached program id on a broken interface, which is what their
  // draw paths gate on, so a failure here disables the pass and a
  // corrected reload restores it from the retained handle.
  if ((backend.gbufferDebugShaderHandle != kInvalidShaderProgram) &&
      !resolve_gbuffer_debug_program_state(backend, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "G-Buffer debug lost required uniforms on shader "
                      "reload — disabled");
  }

  recompute_availability(
      &backend.shadowAvailable,
      (backend.shadowDepthShaderHandle != kInvalidShaderProgram) &&
          resolve_shadow_depth_program_state(backend, dev),
      backend.shadowState.initialized, "cascade shadows");
  recompute_availability(&backend.spotShadowAvailable,
                         backend.shadowAvailable,
                         backend.spotShadowState.initialized, "spot shadows");
  recompute_availability(
      &backend.pointShadowAvailable,
      (backend.shadowDepthPointShaderHandle != kInvalidShaderProgram) &&
          resolve_shadow_depth_point_program_state(backend, dev),
      backend.pointShadowState.initialized, "point shadows");
  recompute_availability(
      &backend.skinningAvailable,
      (backend.gbufferSkinnedShaderHandle != kInvalidShaderProgram) &&
          resolve_gbuffer_skinned_program_state(backend, dev),
      backend.gbufSkinnedBonesParam.valid(), "GPU skinning");
  if ((backend.shadowDepthSkinnedShaderHandle != kInvalidShaderProgram) &&
      !resolve_shadow_depth_skinned_program_state(backend, dev)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "skinned shadow variant lost required state on shader "
                      "reload — skinned meshes cast bind-pose shadows");
  }
  refresh_masked_shadow_programs(backend, dev);

  refresh_post_program_state(backend, dev);
}

namespace {

/// Destroys `shader` when it is loaded and resets it, and invalidates the
/// device program cached from it, when the caller keeps one.
void release_shader(ShaderProgramHandle &shader,
                    DeviceProgramHandle *program = nullptr) noexcept {
  if (shader != kInvalidShaderProgram) {
    destroy_shader_program(shader);
    shader = ShaderProgramHandle{};
  }
  if (program != nullptr) {
    *program = kInvalidDeviceProgram;
  }
}

/// Destroys `texture` when it exists and the device can, and resets it.
void release_texture(DeviceTextureHandle &texture,
                     const RenderDevice *dev) noexcept {
  if ((texture != kInvalidDeviceTexture) && (dev != nullptr) &&
      (dev->destroy_texture != nullptr)) {
    dev->destroy_texture(texture);
    texture = kInvalidDeviceTexture;
  }
}

void destroy_debug_line_resources(BackendState &backend,
                                  const RenderDevice *dev) noexcept {
  if ((backend.debugLineGeometry != kInvalidDeviceGeometry) &&
      (dev != nullptr)) {
    dev->destroy_geometry(backend.debugLineGeometry);
    backend.debugLineGeometry = kInvalidDeviceGeometry;
  }
  if ((backend.debugLineVbo != kInvalidDeviceBuffer) && (dev != nullptr)) {
    dev->destroy_buffer(backend.debugLineVbo);
    backend.debugLineVbo = kInvalidDeviceBuffer;
  }
  release_shader(backend.debugLineShaderHandle, &backend.debugLineProgram);
  backend.debugLineAvailable = false;
}

/// Releases every program, target and texture the backend created.
void destroy_backend_resources(BackendState *backend) noexcept {
  if (backend == nullptr) {
    return;
  }

  shutdown_pass_resources();

  const RenderDevice *dev = render_device();

  // Destroy every view's tile light texture.
  for (RenderViewResources &view : backend->views) {
    if ((view.tileLightTex != kInvalidDeviceTexture) && (dev != nullptr)) {
      dev->destroy_texture(view.tileLightTex);
      view.tileLightTex = kInvalidDeviceTexture;
    }
    view.tileLightTexWidth = 0;
    view.tileLightTexHeight = 0;
  }
  backend->tileBuffer.clear();

  // Destroy per-light data texture.
  release_texture(backend->lightDataTex, dev);

  release_post_passes(*backend, dev);
  destroy_debug_line_resources(*backend, dev);

  // Destroy scene capture render targets.
  destroy_scene_capture_targets(*backend, dev);

  // Destroy every view's bloom and luminance chains.
  for (std::size_t view = 0U; view < kMaxRenderViews; ++view) {
    backend->currentView = view;
    destroy_bloom_resources(*backend);
    destroy_luminance_resources(*backend);
    release_view_post_targets(backend->view(), dev);
  }
  backend->currentView = 0U;
  release_shader(backend->bloomUpsampleShaderHandle,
                 &backend->bloomUpsampleProgram);
  release_shader(backend->bloomDownsampleShaderHandle,
                 &backend->bloomDownsampleProgram);
  release_shader(backend->bloomThresholdShaderHandle,
                 &backend->bloomThresholdProgram);

  // Destroy SSAO resources.
  release_texture(backend->ssaoNoiseTexture, dev);
  release_shader(backend->ssaoBlurShaderHandle, &backend->ssaoBlurProgram);
  release_shader(backend->ssaoShaderHandle, &backend->ssaoProgram);
  backend->ssaoAvailable = false;

  // Destroy shadow map resources.
  shutdown_shadow_maps(backend->shadowState);
  backend->shadowAvailable = false;
  for (RenderViewResources &view : backend->views) {
    view.directionalShadowCacheKey = 0U;
    view.directionalShadowCacheValid = false;
  }
  backend->cascadeAtlasView = kMaxRenderViews;
  release_shader(backend->shadowDepthShaderHandle,
                 &backend->shadowDepthProgram);
  release_masked_shadow_programs(*backend);

  // Destroy spot shadow resources.
  shutdown_spot_shadow_maps(backend->spotShadowState);
  backend->spotShadowAvailable = false;

  // Destroy point shadow resources.
  shutdown_point_shadow_maps(backend->pointShadowState);
  backend->pointShadowAvailable = false;
  release_shader(backend->shadowDepthPointShaderHandle,
                 &backend->shadowDepthPointProgram);

  // Destroy auto-exposure programs (the chains went with each view above).
  release_shader(backend->luminanceShaderHandle, &backend->luminanceProgram);
  release_shader(backend->exposureAdaptShaderHandle,
                 &backend->exposureAdaptProgram);
  backend->autoExposureAvailable = false;

  destroy_brdf_lut_resources(*backend);
  destroy_environment_irradiance_resources(*backend);
  destroy_environment_prefilter_resources(*backend);
  destroy_reflection_probe_resources(*backend);
  destroy_skybox_resources(*backend);

  if ((backend->emptyGeometry != kInvalidDeviceGeometry) &&
      (dev != nullptr)) {
    dev->destroy_geometry(backend->emptyGeometry);
    backend->emptyGeometry = kInvalidDeviceGeometry;
  }
  if ((backend->instanceMatrixBuffer != kInvalidDeviceBuffer) &&
      (dev != nullptr)) {
    dev->destroy_buffer(backend->instanceMatrixBuffer);
    backend->instanceMatrixBuffer = kInvalidDeviceBuffer;
  }
  backend->instanceAttributes.clear();
  backend->staticMeshBatches.clear();

  // GPU skinning state is per-program uniform data; nothing to destroy.
  release_shader(backend->gbufferSkinnedShaderHandle);
  release_shader(backend->shadowDepthSkinnedShaderHandle);
  backend->skinningAvailable = false;

  // Destroy deferred shaders.
  release_shader(backend->gbufferDebugShaderHandle);
  release_shader(backend->deferredLightShaderHandle);
  release_shader(backend->gbufferShaderHandle);
  release_shader(backend->gbufferInstancedShaderHandle,
                 &backend->gbufferInstancedProgram);
  release_shader(backend->depthCopyShaderHandle, &backend->depthCopyProgram);
  backend->deferredAvailable = false;

  release_shader(backend->fxaaShaderHandle, &backend->fxaaProgram);

  release_shader(backend->presentBlitShaderHandle,
                 &backend->presentBlitProgram);

  release_shader(backend->tonemapShaderHandle, &backend->tonemapProgram);

  release_shader(backend->pbrShaderHandle);
  release_shader(backend->pbrInstancedShaderHandle,
                 &backend->pbrInstancedProgram);
  release_shader(backend->defaultShaderHandle);
  release_texture(backend->fallbackTexture2D, dev);
  release_texture(backend->fallbackCubemap, dev);
  backend->pbrProgram = kInvalidDeviceProgram;
  backend->defaultProgram = kInvalidDeviceProgram;
  backend->initialized = false;
  shutdown_gpu_profiler();
}

} // namespace

/// Opens a renderer lifetime for the owning system.
void initialize_renderer() noexcept { open_renderer_lifetime(); }

/// Shuts down the owning system for renderer.
void shutdown_renderer() noexcept {
  // Latched before the early return below, so the contract holds on every
  // path: once this call returns, the module is shut down whether or not
  // it had reached the point of owning device resources.
  close_renderer_lifetime();

  BackendState &backend = backend_state();
  if (!backend.initialized) {
    // No backend resources exist yet, but capture slots may hold texture-
    // system handles that would go stale across a texture-system restart.
    destroy_scene_capture_targets(backend, nullptr);
    backend.sceneCaptureTargets = {};
    // The device's lifetime is its own, not this backend's: bootstrap
    // creates it directly for swapchain-owning backends, a run
    // that never flushes reaches teardown with the backend still cold,
    // and a backend that failed to build leaves a bootstrap-opened device
    // in place. Releasing it here is the module owner closing what
    // was opened — otherwise the device and its swapchain outlive
    // the engine and the next initialization hands back the stale one.
    if (render_device() != nullptr) {
      shutdown_render_device();
    }
    // A failed backend has already unwound its shader system; clearing the
    // state here is what lets the next lifetime build the backend again
    // rather than inherit the latched failure.
    backend = BackendState{};
    reset_renderer_public_state();
    return;
  }

  destroy_backend_resources(&backend);
  shutdown_shader_system();
  shutdown_render_device();

  backend = BackendState{};
  reset_renderer_public_state();
}

const char *scene_rendering_failure() noexcept {
  const BackendState &backend = backend_state();
  return backend.failed ? backend.failureReason.data() : nullptr;
}

/// Sets the requested value for active camera.
void set_active_camera(const CameraState &camera) noexcept {
  renderer_context().activeCamera = camera;
}

bool set_shader_root_path(const char *path) noexcept {
  char *root = renderer_context().shaderRootPath;
  const std::size_t capacity = sizeof(renderer_context().shaderRootPath);
  const std::size_t len = (path != nullptr) ? std::strlen(path) : 0U;
  if ((len == 0U) || (len >= capacity)) {
    core::log_message(core::LogLevel::Error, "renderer",
                      (len == 0U) ? "shader root path is empty; kept the "
                                    "previous root"
                                  : "shader root path does not fit; kept "
                                    "the previous root");
    return false;
  }
  std::memcpy(root, path, len + 1U);
  if (root[len - 1U] == '/') {
    root[len - 1U] = '\0';
  }
  return true;
}

/// Sets the Game view's size override.
void set_game_view_size(int width, int height) noexcept {
  renderer_context().gameViewWidth = (width > 0) ? width : 0;
  renderer_context().gameViewHeight = (height > 0) ? height : 0;
}

void game_view_size(int *outWidth, int *outHeight) noexcept {
  int width = renderer_context().gameViewWidth;
  int height = renderer_context().gameViewHeight;
  if ((width <= 0) || (height <= 0)) {
    // The back buffer, not the window: the window can already have its new
    // size on a frame that still presents to the old back buffer.
    device_back_buffer_size(render_device(), &width, &height);
  }
  if (outWidth != nullptr) {
    *outWidth = (width > 0) ? width : 1;
  }
  if (outHeight != nullptr) {
    *outHeight = (height > 0) ? height : 1;
  }
}

/// Sets the requested value for skybox texture.
void set_skybox_texture(TextureHandle cubemap) noexcept {
  renderer_context().activeSkyboxTexture = cubemap;
}

TextureHandle get_skybox_texture() noexcept {
  return renderer_context().activeSkyboxTexture;
}

CameraState get_active_camera() noexcept {
  return renderer_context().activeCamera;
}

DeviceTextureHandle get_render_view_texture(RenderViewId view) noexcept {
  const std::size_t index = render_view_index(view);
  if ((index >= kMaxRenderViews) || !backend_state().views[index].hasImage) {
    return kInvalidDeviceTexture;
  }
  const PassResources &passRes = get_pass_resources(index);
  if (backend_state().views[index].fxaaApplied) {
    return pass_resource_texture(passRes.sceneColor);
  }
  return pass_resource_texture(passRes.finalColor);
}

CameraState render_view_camera(RenderViewId view) noexcept {
  const std::size_t index = render_view_index(view);
  return (index < kMaxRenderViews) ? backend_state().views[index].camera
                                   : CameraState{};
}

std::uint64_t render_view_frame_count(RenderViewId view) noexcept {
  const std::size_t index = render_view_index(view);
  return (index < kMaxRenderViews) ? backend_state().views[index].renderedFrames
                                   : 0U;
}

RendererFrameStats renderer_get_last_frame_stats() noexcept {
  return renderer_context().lastFrameStats;
}

} // namespace engine::renderer
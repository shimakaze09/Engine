// Implements command buffer behavior for the Engine renderer system.

#include "engine/renderer/command_buffer.h"
#include "command_buffer_capture.h"
#include "command_buffer_context.h"
#include "command_buffer_ibl.h"
#include "command_buffer_math.h"
#include "command_buffer_post_resources.h"
#include "command_buffer_reflection_probes.h"
#include "command_buffer_sky.h"
#include "renderer_lifetime_latch.h"

#if defined(ENGINE_TEST_HOOKS)
#include "command_buffer_test_hooks.h"
#endif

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
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"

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

ShaderProgramHandle
load_configured_compute_program(const char *computeShader) noexcept {
  char computePath[512]{};
  if (!make_shader_path(computeShader, computePath, sizeof(computePath))) {
    return ShaderProgramHandle{};
  }
  return load_compute_program(computePath);
}

bool configured_shader_is_cooked(const char *fileName) noexcept {
  char path[512]{};
  return make_shader_path(fileName, path, sizeof(path)) &&
         shader_is_cooked(path);
}

/// Loads a shader-pair variant from the configured shader root with the
/// given preprocessor defines.
ShaderProgramHandle load_configured_shader_variant(
    const char *vertexShader, const char *fragmentShader,
    const ShaderDefine *defines, std::size_t defineCount) noexcept {
  char fragmentPath[512]{};
  if (!make_shader_path(fragmentShader, fragmentPath, sizeof(fragmentPath))) {
    return ShaderProgramHandle{};
  }
  return load_configured_vertex_variant(vertexShader, fragmentPath, defines,
                                        defineCount);
}

ShaderProgramHandle load_configured_vertex_variant(
    const char *vertexShader, const char *fragmentPath,
    const ShaderDefine *defines, std::size_t defineCount) noexcept {
  char vertexPath[512]{};
  if (!make_shader_path(vertexShader, vertexPath, sizeof(vertexPath))) {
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
  register_post_cvars();

  backend.programCacheEpoch = shader_reload_epoch();
  backend.initialized = true;
  return true;
}

namespace {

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
  EnvironmentBakePrograms &bake = backend.environmentBake;
  recompute_availability(&bake.available,
                         (bake.stripsShader != kInvalidShaderProgram) &&
                             (bake.lobeShader != kInvalidShaderProgram) &&
                             resolve_environment_bake_program_state(bake, dev),
                         skyGeometryReady, "environment bake");
  recompute_availability(
      &backend.environmentBrdfLutAvailable,
      (backend.environmentBrdfLutShaderHandle != kInvalidShaderProgram) &&
          resolve_environment_brdf_lut_program_state(backend, dev),
      true, "BRDF LUT");
}

} // namespace

void refresh_backend_program_state(BackendState &backend,
                                   const RenderDevice *dev) noexcept {
  if (dev == nullptr) {
    return;
  }

  backend.depthCopyProgram =
      shader_device_program(backend.depthCopyShaderHandle);
  if ((backend.depthCopyProgram != kInvalidDeviceProgram) &&
      (dev->shader_param != nullptr)) {
    backend.depthCopyDepthLoc =
        dev->shader_param(backend.depthCopyProgram, "uDepth");
  }

  // Every family recomputes availability from scratch: reflection is
  // re-evaluated on each reload while resource readiness (geometry and
  // targets) is reload-invariant, so a corrected shader re-enables its
  // feature instead of latching it off.
  refresh_sky_program_state(backend, dev);

  // The frame passes re-read the programs they own, each recomputing its
  // availability as the families above do.
  resolve_frame_pass_set(backend.framePasses, dev);
}

namespace {

/// Destroys `shader` when it is loaded and resets it, and invalidates
/// `program`, the device program cached from it.
void release_shader(ShaderProgramHandle &shader,
                    DeviceProgramHandle &program) noexcept {
  if (shader != kInvalidShaderProgram) {
    destroy_shader_program(shader);
    shader = ShaderProgramHandle{};
  }
  program = kInvalidDeviceProgram;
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

/// Releases every program, target and texture the backend created.
void destroy_backend_resources(BackendState *backend) noexcept {
  if (backend == nullptr) {
    return;
  }

  const RenderDevice *dev = render_device();

  // The passes' view targets hold view textures the next call destroys.
  release_post_passes(*backend, dev);
  shutdown_pass_resources();

  // Destroy scene capture render targets.
  destroy_scene_capture_targets(*backend, dev);

  // The shadow maps; their programs are the shadows row's.
  shutdown_shadow_maps(backend->shadowState);
  for (RenderViewResources &view : backend->views) {
    view.cascadeCacheValid.fill(false);
  }
  shutdown_spot_shadow_maps(backend->spotShadowState);
  shutdown_point_shadow_maps(backend->pointShadowState);

  destroy_brdf_lut_resources(*backend);
  destroy_environment_bake_resources(*backend);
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

  release_shader(backend->depthCopyShaderHandle, backend->depthCopyProgram);

  release_texture(backend->fallbackTexture2D, dev);
  release_texture(backend->fallbackCubemap, dev);
  backend->initialized = false;
  shutdown_gpu_profiler();
}

} // namespace

void fail_backend_without_passes() noexcept {
  BackendState &backend = backend_state();
  char reason[640] = {};
  const char *missing = frame_pass_set_missing_required(backend.framePasses);
  if (missing != nullptr) {
    describe_shader_failure(missing, reason, sizeof(reason));
  } else {
    std::snprintf(reason, sizeof(reason), "%s",
                  "the renderer's frame pass table is unsound; the log "
                  "names the pass");
  }
  destroy_backend_resources(&backend);
  shutdown_shader_system();
  reset_backend_on_failure(reason);
}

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

// Each of these only ever grows, so their sum moves when one of them does.
std::uint64_t view_pipelines_stamp() noexcept {
  const FlushCVars &cvars = backend_state().cvars;
  return cvars.deferred.change_stamp() + cvars.taa.change_stamp() +
         cvars.fxaa.change_stamp() + cvars.shadows.change_stamp() +
         cvars.spotShadows.change_stamp() + cvars.pointShadows.change_stamp() +
         shader_reload_epoch();
}

RendererFrameStats renderer_get_last_frame_stats() noexcept {
  return renderer_context().lastFrameStats;
}

#if defined(ENGINE_TEST_HOOKS)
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

bool render_view_follows_last_image(RenderViewId view) noexcept {
  const std::size_t index = render_view_index(view);
  return (index < kMaxRenderViews) &&
         backend_state().views[index].followsLastImage;
}
#endif

} // namespace engine::renderer
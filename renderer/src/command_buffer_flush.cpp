// Implements the renderer frame flush orchestration: per-frame setup
// (targets, camera, the fog settings read from their cvars, environment
// IBL baked before any lighting pass so both paths can sample it,
// opaque/transparent partition) and dispatch through the pass TUs sharing
// FrameFlushContext.

#include "engine/renderer/command_buffer.h"

#include "command_buffer_capture.h"
#include "command_buffer_context.h"
#include "command_buffer_ibl.h"
#include "command_buffer_math.h"
#include "command_buffer_post_resources.h"
#include "command_buffer_reflection_probes.h"
#include "command_buffer_sky.h"
#include "dof_pass.h"
#include "forward_programs.h"
#include "taa_pass.h"
#include "velocity_pass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "command_buffer_flush_internal.h"
#include "command_buffer_init_internal.h"
#include "engine/core/cvar.h"
#include "engine/core/debug_draw.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/dynamic_resolution.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"
#include "frame_pass.h"
#include "gpu_pass_scope.h"
#include "offscreen_instance_sets.h"

namespace engine::renderer {

namespace {

/// One view's camera matrices for a frame: its projection carries the
/// frame's temporal AA jitter while that runs, and the unjittered
/// view-projection is kept beside it for the resolve's reprojection.
struct ViewMatrices final {
  math::Mat4 view{};
  math::Mat4 projection{};
  math::Mat4 viewProjection{};
  math::Mat4 unjitteredViewProjection{};
  float nearPlane = 0.1F;
  float farPlane = 100.0F;
};

ViewMatrices view_matrices(BackendState &backend, const CameraState &camera,
                           float aspect, int drawableWidth,
                           int drawableHeight) noexcept {
  ViewMatrices m{};
  m.view = math::look_at(camera.position, camera.target, camera.up);
  const CameraDepthRange depthRange = camera_depth_range(camera);
  m.nearPlane = depthRange.nearPlane;
  m.farPlane = depthRange.farPlane;
  const math::Mat4 projection = camera_projection_matrix(camera, aspect);
  m.unjitteredViewProjection = math::mul(projection, m.view);
  m.projection = jitter_projection(
      projection, engine_view_jitter(backend, drawableWidth, drawableHeight));
  m.viewProjection = math::mul(m.projection, m.view);
  return m;
}

/// How many draws `view` holds; a view with a count and no data is
/// logged and holds none.
std::size_t checked_draw_count(const CommandBufferView &view) noexcept {
  if ((view.count > 0U) && (view.data == nullptr)) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "draw command view is invalid");
  }
  return (view.data != nullptr) ? static_cast<std::size_t>(view.count) : 0U;
}

/// Length of the opaque run a sorted draw list starts with.
std::size_t opaque_prefix_count(const CommandBufferView &view) noexcept {
  std::size_t count = 0U;
  for (std::size_t i = 0U; (view.data != nullptr) && (i < view.count); ++i) {
    if (draw_key_is_transparent(view.data[i].sortKey)) {
      break;
    }
    count = i + 1U;
  }
  return count;
}

/// Creates or resizes view `viewIndex`'s targets for a drawable of
/// `width` x `height`, sharing the textures of targets the engine's passes
/// never need at once (their frame resources' lifetimes in the backend's
/// pass set). The size is recorded only once the targets exist at it, so
/// a failed create or resize retries next frame instead of rendering into
/// stale or missing targets forever.
void ensure_view_targets(BackendState &backend, std::size_t viewIndex,
                         int width, int height) noexcept {
  RenderViewResources &view = backend.view();
  if ((view.lastWidth == width) && (view.lastHeight == height)) {
    return;
  }
  const FramePassSet &passes = backend.framePasses;
  const PassResourceLifetimes lifetimes{
      .sceneColor = frame_pass_set_lifetime(passes, FrameResource::SceneColor),
      .sceneDepth = frame_pass_set_lifetime(passes, FrameResource::SceneDepth),
      .finalColor = frame_pass_set_lifetime(passes, FrameResource::FinalColor),
      .gbuffer = frame_pass_set_lifetime(passes, FrameResource::GBuffer),
      .ambientOcclusion =
          frame_pass_set_lifetime(passes, FrameResource::AmbientOcclusion)};
  const bool ready =
      ((view.lastWidth == 0) && (view.lastHeight == 0))
          ? initialize_pass_resources(width, height, viewIndex, lifetimes)
          : resize_pass_resources(width, height, viewIndex, lifetimes);
  if (ready) {
    view.lastWidth = width;
    view.lastHeight = height;
  }
}

/// Whether `view` has targets to draw into: none until the device has made
/// them once, while a resize it refuses leaves the view its old ones.
bool has_targets(const RenderViewResources &view) noexcept {
  return view.lastWidth > 0;
}

/// Readies the backend for one view's flush. The Game view's is the
/// frame's first device work, so the device brings its swapchain to the
/// window here, before any pass binds, and the GPU profiler's frame and
/// any quality preset change start with it. A hot reload replaced device
/// program objects, so every cached program handle and shader param is
/// re-resolved before any pass binds one.
void begin_view_flush(BackendState &backend, const RenderDevice *dev,
                      std::size_t viewIndex, bool gameView) noexcept {
  backend.currentView = viewIndex;
  if (gameView) {
    device_begin_frame(dev);
  }
  const std::uint64_t reloadEpoch = shader_reload_epoch();
  if (backend.programCacheEpoch != reloadEpoch) {
    refresh_backend_program_state(backend, dev);
    backend.programCacheEpoch = reloadEpoch;
  }
  if (gameView) {
    gpu_profiler_begin_frame();
    apply_quality_preset_if_changed();
  }
}

/// The sky environment's image-based light, baked on first use of each
/// environment; unavailable when there is none or a bake failed.
IblSelection sky_ibl(BackendState &backend, const RenderDevice *dev,
                     TextureHandle envTexture,
                     DeviceTextureHandle envSkyboxTexture,
                     const ReflectionProbeBakeSettings &settings) noexcept {
  const GpuPassScope label(dev, {nullptr, "environment"});
  IblSelection skyIbl{};
  if (envSkyboxTexture != kInvalidDeviceTexture) {
    IblBakeSource skySource{};
    skySource.cubemap = envSkyboxTexture;
    skySource.texture = envTexture;
    int faceHeight = 0;
    static_cast<void>(
        texture_size(envTexture, &skySource.faceSize, &faceHeight));
    skyIbl.prefiltered = ensure_prefiltered_environment(
        backend, dev, backend.skyEnvironment, skySource, settings);
    skyIbl.irradiance = ensure_irradiance_environment(
        backend, dev, backend.skyEnvironment, skySource, settings);
    skyIbl.prefilteredMipLevels = backend.skyEnvironment.prefiltered.mipLevels;
  }
  skyIbl.available = (skyIbl.prefiltered != kInvalidDeviceTexture) &&
                     (skyIbl.irradiance != kInvalidDeviceTexture) &&
                     (backend.brdfLutTexture != kInvalidDeviceTexture);
  return skyIbl;
}

/// Groups the view's opaque draws into instanced batches and returns how
/// many there are. A failed grow leaves the buffer empty instead of
/// terminating the process, and build_static_mesh_batches treats zero
/// capacity as no batches, so opaque instancing degrades to none for the
/// frame.
std::size_t static_mesh_batches(BackendState &backend,
                                const CommandBufferView &view,
                                std::size_t opaqueCount) noexcept {
  if ((backend.staticMeshBatches.size() < opaqueCount) &&
      !backend.staticMeshBatches.allocate(opaqueCount)) {
    static bool warnedBatchAllocFailure = false;
    if (!warnedBatchAllocFailure) {
      core::log_message(core::LogLevel::Warning, "renderer",
                        "static mesh batch buffer allocation failed; "
                        "opaque batching skipped this frame");
      warnedBatchAllocFailure = true;
    }
  }
  return build_static_mesh_batches(view, 0U, opaqueCount,
                                   backend.staticMeshBatches.data(),
                                   backend.staticMeshBatches.size());
}

/// The GPU profiler's last timings of `view`'s passes. The scene's opaque
/// surfaces are the forward path's or, deferred, the G-buffer's and its
/// lighting's; the path that did not run took 0.
void record_gpu_pass_timings(RenderViewId view,
                             RendererFrameStats &stats) noexcept {
  const auto took = [view](GpuPassId pass) noexcept {
    return gpu_profiler_pass_ms(pass, view);
  };
  stats.gpuTimingAvailable = gpu_profiler_supported();
  stats.gpuGBufferMs = took(GpuPassId::GBuffer);
  stats.gpuDeferredLightMs = took(GpuPassId::DeferredLighting);
  stats.gpuSceneMs =
      took(GpuPassId::Scene) + stats.gpuGBufferMs + stats.gpuDeferredLightMs;
  stats.gpuSsaoMs = took(GpuPassId::SSAO);
  stats.gpuDecalMs = took(GpuPassId::Decals);
  stats.gpuTonemapMs = took(GpuPassId::Tonemap);
  stats.gpuBloomMs = took(GpuPassId::Bloom);
  stats.gpuShadowMapMs = took(GpuPassId::ShadowMap);
  stats.gpuSpotShadowMs = took(GpuPassId::SpotShadowMap);
  stats.gpuPointShadowMs = took(GpuPassId::PointShadowMap);
  stats.gpuAutoExposureMs = took(GpuPassId::AutoExposure);
}

/// Adds to `stats` what `dev` counted of its last frame: the textures and
/// buffers it holds with their bytes, the passes it opened against their
/// budget, and the calls that drew it.
void record_device_frame_stats(const RenderDevice *dev,
                               RendererFrameStats &stats) noexcept {
  if ((dev != nullptr) && (dev->debug_stats != nullptr)) {
    const DeviceDebugStats deviceStats = dev->debug_stats();
    stats.gpuTextures = deviceStats.liveTextures;
    stats.gpuTextureBytes = deviceStats.textureBytes;
    stats.gpuBuffers = deviceStats.liveBuffers;
    stats.gpuBufferBytes = deviceStats.bufferBytes;
    stats.driverMemoryBytes = deviceStats.driverMemoryBytes;
    stats.driverMemoryBudgetBytes = deviceStats.driverMemoryBudgetBytes;
    stats.framePasses = deviceStats.framePasses;
    stats.peakFramePasses = deviceStats.peakFramePasses;
    stats.framePassBudget = dev->caps.maxFramePasses;
    stats.deviceBinds = deviceStats.frameBinds;
    stats.deviceParamUploads = deviceStats.frameParamUploads;
    stats.deviceDraws = deviceStats.frameDraws;
    stats.devicePipelines = deviceStats.framePipelines;
    stats.pipelinesReused = deviceStats.pipelinesReused;
    stats.pipelinesCompiled = deviceStats.pipelinesCompiled;
  }
}

/// Whether the frame's stats are `view`'s: the Game view's, or the Scene
/// view's in a frame whose Game view, flushed before it, drew no scene.
bool reports_frame(const BackendState &backend, RenderViewId view) noexcept {
  constexpr std::size_t kGame = render_view_index(RenderViewId::Game);
  return (view == RenderViewId::Game) ||
         ((view == RenderViewId::Scene) && !backend.views[kGame].hasImage);
}

/// Makes `counted`, what `view`'s flush counted, the frame's stats, with the
/// GPU time of that view's passes and what `dev` holds and did.
void publish_frame_stats(const RenderDevice *dev, RenderViewId view,
                         const RendererFrameStats &counted) noexcept {
  RendererFrameStats stats = counted;
  record_gpu_pass_timings(view, stats);
  record_device_frame_stats(dev, stats);
  renderer_context().lastFrameStats = stats;
}

/// Builds the backend, then its frame pass set, once each, before its
/// first view draws. The pass table is fixed at build time, so a pass
/// reading what no earlier pass writes is a programming error reported
/// then, rather than a stale target drawn every frame. A refused set, or
/// one without a required pass, fails the backend as a failed init does
/// (fail_backend_without_passes); false then and on every later call.
bool prepare_backend() noexcept {
  if (!initialize_backend()) {
    return false;
  }
  FramePassSet &set = backend_state().framePasses;
  if (prepare_frame_pass_set(set, engine_frame_passes(), render_device()) &&
      (frame_pass_set_missing_required(set) == nullptr)) {
    return true;
  }
  fail_backend_without_passes();
  return false;
}

} // namespace

bool view_uses_deferred(const BackendState &backend) noexcept {
  return engine_deferred_available(backend) &&
         backend.cvars.deferred.get_bool(true);
}

DistanceFogSettings
distance_fog_settings_from_cvars(BackendState &backend) noexcept {
  const FlushCVars &cvars = backend.cvars;
  DistanceFogSettings settings{};

  // String cvars are read under the registry lock, so the flush re-parses
  // each one only when its change stamp moved and otherwise serves the
  // cached value; the fallbacks are the DistanceFogSettings defaults, the
  // same values an unregistered cvar (stamp 0) leaves in the cache.
  const std::uint64_t modeStamp = cvars.fogMode.change_stamp();
  if (modeStamp != backend.fogModeStamp) {
    backend.fogMode = parse_distance_fog_mode(cvars.fogMode.get_string("exp2"));
    backend.fogModeStamp = modeStamp;
  }
  settings.mode = backend.fogMode;

  const std::uint64_t colorStamp = cvars.fogColor.change_stamp();
  if (colorStamp != backend.fogColorStamp) {
    math::Vec3 color = settings.color;
    backend.fogColor = parse_distance_fog_color(
                           cvars.fogColor.get_string("0.55 0.65 0.75"), &color)
                           ? color
                           : settings.color;
    backend.fogColorStamp = colorStamp;
  }
  settings.color = backend.fogColor;

  settings.start = cvars.fogStart.get_float(settings.start);
  settings.end = cvars.fogEnd.get_float(settings.end);
  settings.density = cvars.fogDensity.get_float(settings.density);

  return normalize_distance_fog_settings(settings);
}

HeightFogSettings
height_fog_settings_from_cvars(const FlushCVars &cvars) noexcept {
  HeightFogSettings settings{};
  settings.enabled = cvars.heightFog.get_bool(settings.enabled);
  settings.baseHeight = cvars.heightFogBase.get_float(settings.baseHeight);
  settings.density = cvars.heightFogDensity.get_float(settings.density);
  settings.falloff = cvars.heightFogFalloff.get_float(settings.falloff);
  settings.stepCount = cvars.heightFogSteps.get_int(settings.stepCount);
  return normalize_height_fog_settings(settings);
}

/// The fog `view` draws with: the scene's, the cvars', or none, as
/// r_fog_source says. A scene's height fog takes r_height_fog_steps, a
/// quality setting rather than content.
void view_fog_settings(BackendState &backend, const RenderViewDesc &view,
                       DistanceFogSettings *distance,
                       HeightFogSettings *height) noexcept {
  const std::uint64_t stamp = backend.cvars.fogSource.change_stamp();
  if (stamp != backend.fogSourceStamp) {
    backend.fogSource =
        parse_fog_source(backend.cvars.fogSource.get_string("scene"));
    backend.fogSourceStamp = stamp;
  }
  if (backend.fogSource == FogSource::Cvars) {
    *distance = distance_fog_settings_from_cvars(backend);
    *height = height_fog_settings_from_cvars(backend.cvars);
    return;
  }
  *distance = DistanceFogSettings{};
  distance->mode = DistanceFogMode::Off;
  *height = HeightFogSettings{};
  height->enabled = false;
  if ((backend.fogSource == FogSource::Scene) && (view.fog != nullptr)) {
    *distance = normalize_distance_fog_settings(view.fog->distance);
    HeightFogSettings scene = view.fog->height;
    scene.stepCount = backend.cvars.heightFogSteps.get_int(scene.stepCount);
    *height = normalize_height_fog_settings(scene);
  }
}

const SceneLightData &
sanitize_scene_light_counts(const SceneLightData &lights,
                            SceneLightData &storage) noexcept {
  if ((lights.pointLightCount <= kMaxPointLights) &&
      (lights.spotLightCount <= kMaxSpotLights)) {
    return lights;
  }
  core::log_message(core::LogLevel::Warning, "renderer",
                    "scene light counts exceed fixed capacities; clamped");
  storage = lights;
  storage.pointLightCount =
      std::min(lights.pointLightCount, kMaxPointLights);
  storage.spotLightCount = std::min(lights.spotLightCount, kMaxSpotLights);
  return storage;
}

namespace {

/// A view's back-buffer size, at least 1x1, and the size its scene passes
/// render at.
struct ViewSize final {
  int backbufferWidth = 1;
  int backbufferHeight = 1;
  int drawableWidth = 1;
  int drawableHeight = 1;
};

/// `view`'s sizes: its own, or the Game view's when it names none.
ViewSize view_size(const RenderViewDesc &view) noexcept {
  ViewSize size{};
  int width = view.width;
  int height = view.height;
  if ((width <= 0) || (height <= 0)) {
    game_view_size(&width, &height);
  }
  size.backbufferWidth = std::max(1, width);
  size.backbufferHeight = std::max(1, height);
  // Device reach: scene passes render at the effective render
  // scale and the final present upsamples; the back buffer (and the
  // camera aspect, to avoid rounding drift) stays at full size.
  const float renderScale = render_scale();
  size.drawableWidth =
      std::max(1, static_cast<int>(static_cast<float>(size.backbufferWidth) *
                                   renderScale));
  size.drawableHeight =
      std::max(1, static_cast<int>(static_cast<float>(size.backbufferHeight) *
                                   renderScale));
  return size;
}

/// The Game view's frame when it draws nothing: the back buffer follows
/// the window and is cleared, and the view holds no image. What the editor's
/// UI costs is still timed and counted.
void clear_for_ui(std::size_t viewIndex) noexcept {
  const RenderDevice *dev = render_device();
  device_begin_frame(dev);
  gpu_profiler_begin_frame();
  backend_state().views[viewIndex].hasImage = false;
  if (dev != nullptr) {
    clear_back_buffer(dev);
  }
  publish_frame_stats(dev, RenderViewId::Game, RendererFrameStats{});
}

/// Ends the flush of a view that draws no scene this frame: it holds no
/// image, and the Game view leaves the back buffer clear and the frame's
/// stats without a draw, until a view flushed after it reports its own.
void draw_no_scene(BackendState &backend, const RenderDevice *dev,
                   bool gameView) noexcept {
  backend.view().hasImage = false;
  if (gameView) {
    clear_back_buffer(dev);
    publish_frame_stats(dev, RenderViewId::Game, RendererFrameStats{});
  }
}

/// Starts the next image of `view`, whose scene is drawn as `desc` says;
/// its targets hold that image from here on.
void begin_view_image(RenderViewResources &view,
                      const RenderViewDesc &desc) noexcept {
  view.followsLastImage = view.hasImage && !desc.cut &&
                          (view.camera.projection == desc.camera.projection);
  view.camera = desc.camera;
  ++view.renderedFrames;
  view.hasImage = true;
}

} // namespace

void flush_renderer_view(const RenderViewDesc &view,
                         CommandBufferView commandBufferView,
                         const GpuMeshRegistry *registry, float timeSeconds,
                         const SceneLightData &rawLights,
                         CommandBufferView auxiliaryView) noexcept {
  const std::size_t viewIndex = render_view_index(view.id);
  if (viewIndex >= kMaxRenderViews) {
    return;
  }
  // The Game view owns the frame: its flush runs first, does the
  // once-per-frame work, and clears and presents the back buffer. Any other
  // view renders into its own targets only.
  const bool gameView = (view.id == RenderViewId::Game);
  // A Game view that draws no scene and prepares nothing only clears the
  // back buffer for the editor's UI: the backend's programs, targets and
  // bakes are never made, as the project hub's frames need.
  if (gameView && !view.drawScene && !view.preparesFrame) {
    clear_for_ui(viewIndex);
    return;
  }
  if (!prepare_backend()) {
    return;
  }

  // The flush runs on the render thread only, so one static sanitized
  // copy backs the rare oversized-count case without per-frame cost.
  static SceneLightData sanitizedLightStorage;
  const SceneLightData &lights =
      sanitize_scene_light_counts(rawLights, sanitizedLightStorage);

  BackendState &backend = backend_state();
  const RenderDevice *dev = render_device();
  const GpuPassScope label(dev, {render_view_name(viewIndex), "setup"});
  begin_view_flush(backend, dev, viewIndex, gameView);
  RendererFrameStats frameStats{};

  const ViewSize size = view_size(view);
  const int backbufferWidth = size.backbufferWidth;
  const int backbufferHeight = size.backbufferHeight;
  const int drawableWidth = size.drawableWidth;
  const int drawableHeight = size.drawableHeight;

  ensure_view_targets(backend, viewIndex, drawableWidth, drawableHeight);

  const PassResources &passRes = get_pass_resources(viewIndex);
  const ReflectionProbeBakeSettings environmentBakeSettings =
      cvar_reflection_probe_bake_settings(backend.cvars);
  DistanceFogSettings fogSettings{};
  HeightFogSettings heightFogSettings{};
  view_fog_settings(backend, view, &fogSettings, &heightFogSettings);
  static_cast<void>(ensure_brdf_lut(backend, dev, environmentBakeSettings));

  // An environment lights the scene whatever sky is drawn: r_sky_model
  // picks what the sky pass shows, and a set environment is image-based
  // light for every model.
  const TextureHandle envTexture = renderer_context().activeSkyboxTexture;
  const DeviceTextureHandle envSkyboxTexture =
      active_skybox_device_texture(backend);
  const IblSelection skyIbl = sky_ibl(backend, dev, envTexture,
                                      envSkyboxTexture, environmentBakeSettings);

  const bool useDeferred = view_uses_deferred(backend);
  const int gbufferDebugMode = backend.cvars.gbufferDebug.get_int(0);

  const float aspect = static_cast<float>(backbufferWidth) /
                       static_cast<float>(backbufferHeight);
  const CameraState &camera = view.camera;
  const ViewMatrices matrices = view_matrices(backend, camera, aspect,
                                              drawableWidth, drawableHeight);

  const std::size_t totalCount = checked_draw_count(commandBufferView);
  const std::size_t opaqueCount = opaque_prefix_count(commandBufferView);
  const std::size_t auxiliaryOpaqueCount = opaque_prefix_count(auxiliaryView);

  // Probes bake in the Game view's flush whether or not the Game view is
  // shown: the editor's Scene view is lit by them too.
  if (gameView && (registry != nullptr)) {
    OffscreenSceneInputs probeInputs{};
    probeInputs.backend = &backend;
    probeInputs.dev = dev;
    probeInputs.registry = registry;
    probeInputs.mainView = commandBufferView;
    probeInputs.mainOpaqueCount = opaqueCount;
    probeInputs.mainTotalCount = totalCount;
    probeInputs.auxiliaryView = auxiliaryView;
    probeInputs.auxiliaryOpaqueCount = auxiliaryOpaqueCount;
    probeInputs.lights = &lights;
    probeInputs.timeSeconds = timeSeconds;
    probeInputs.fogSettings = fogSettings;
    probeInputs.heightFogSettings = heightFogSettings;
    probeInputs.frameStats = &frameStats;
    attach_probe_draws(backend, view, &probeInputs);
    bake_pending_reflection_probe(probeInputs, skyIbl, envSkyboxTexture);
  }

  if ((registry == nullptr) || !view.drawScene ||
      !has_targets(backend.view())) {
    draw_no_scene(backend, dev, gameView);
    return;
  }
  begin_view_image(backend.view(), view);
  const IblSelection viewIbl =
      select_view_environment(backend, camera.position, skyIbl);
  record_view_environment(backend.view(), viewIbl);
  const std::size_t opaqueBatchCount =
      static_mesh_batches(backend, commandBufferView, opaqueCount);

  FrameFlushContext ctx{backend,
                        dev,
                        commandBufferView,
                        registry,
                        lights,
                        timeSeconds,
                        passRes,
                        drawableWidth,
                        drawableHeight,
                        fogSettings,
                        heightFogSettings,
                        envSkyboxTexture,
                        viewIbl,
                        matrices.view,
                        matrices.projection,
                        matrices.viewProjection,
                        matrices.nearPlane,
                        matrices.farPlane,
                        opaqueCount,
                        totalCount,
                        opaqueBatchCount,
                        gbufferDebugMode};
  ctx.backbufferWidth = backbufferWidth;
  ctx.backbufferHeight = backbufferHeight;
  ctx.ownsBackBuffer = gameView;
  ctx.deferred = useDeferred;
  ctx.unjitteredViewProjection = matrices.unjitteredViewProjection;
  ctx.frameStats = frameStats;
  if ((auxiliaryView.data != nullptr) && (auxiliaryView.count > 0U)) {
    ctx.auxiliaryView = auxiliaryView;
    ctx.auxiliaryOpaqueCount = auxiliaryOpaqueCount;
  }

  ctx.viewDesc = &view;
  run_frame_pass_set(backend.framePasses, ctx);
  if (reports_frame(backend, view.id)) {
    publish_frame_stats(dev, view.id, ctx.frameStats);
  }
}

} // namespace engine::renderer
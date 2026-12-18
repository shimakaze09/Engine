// Implements the engine's table of a view's passes (frame_pass.h): which
// resources each reads and writes, when it runs, and the state it owns.
// Kept apart from the table's mechanism, which links without the passes'
// bodies.

#include "frame_pass.h"

#include "auto_exposure_pass.h"
#include "bloom_pass.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_post_resources.h"
#include "debug_overlay_pass.h"
#include "decal_pass.h"
#include "deferred_lighting_pass.h"
#include "depth_pyramid.h"
#include "dof_pass.h"
#include "forward_over_pass.h"
#include "forward_programs.h"
#include "fxaa_pass.h"
#include "gbuffer_pass.h"
#include "instance_set_pass.h"
#include "motion_blur_pass.h"
#include "overlay_pass.h"
#include "particle_pass.h"
#include "present_pass.h"
#include "shadow_programs.h"
#include "sky_pass.h"
#include "ssao_pass.h"
#include "taa_pass.h"
#include "tonemap_pass.h"
#include "velocity_pass.h"

#include <array>
#include <string_view>

#include "engine/renderer/command_buffer.h"

namespace engine::renderer {

namespace {

constexpr FrameResourceSet kShadowMaps =
    frame_resource_bit(FrameResource::ShadowMaps);
constexpr FrameResourceSet kGBuffer =
    frame_resource_bit(FrameResource::GBuffer);
constexpr FrameResourceSet kAmbientOcclusion =
    frame_resource_bit(FrameResource::AmbientOcclusion);
constexpr FrameResourceSet kSceneColor =
    frame_resource_bit(FrameResource::SceneColor);
constexpr FrameResourceSet kSceneDepth =
    frame_resource_bit(FrameResource::SceneDepth);
constexpr FrameResourceSet kVelocity =
    frame_resource_bit(FrameResource::Velocity);
constexpr FrameResourceSet kPostInput =
    frame_resource_bit(FrameResource::PostInput);
constexpr FrameResourceSet kBloom = frame_resource_bit(FrameResource::Bloom);
constexpr FrameResourceSet kExposure =
    frame_resource_bit(FrameResource::Exposure);
constexpr FrameResourceSet kFinalColor =
    frame_resource_bit(FrameResource::FinalColor);

/// The temporal AA row's name, which the frame setup finds its state by.
constexpr const char *kTemporalAaRow = "temporal aa";

bool is_game_view(const FrameFlushContext &ctx) noexcept {
  return ctx.ownsBackBuffer;
}
bool is_deferred(const FrameFlushContext &ctx) noexcept { return ctx.deferred; }

/// The shadow programs, the shadows row's state. Not required: each
/// family is soft, so the row runs with whichever came up.
constexpr FramePassLifecycle kShadowState =
    make_frame_pass_lifecycle<ShadowPrograms, &init_shadow_programs,
                              &resolve_shadow_programs,
                              &release_shadow_programs>();

const InstanceSetList *
view_instance_sets(const FrameFlushContext &ctx) noexcept {
  return (ctx.viewDesc != nullptr) ? ctx.viewDesc->instanceSets : nullptr;
}

/// Instance sets draw into the deferred path's G-buffer or the forward
/// path's scene target, and into the scene captures and reflection probes
/// on either, wherever renderer_draws_instance_sets says the programs
/// loaded.
bool draws_instance_sets(const FrameFlushContext &ctx) noexcept {
  return renderer_draws_instance_sets() &&
         instance_set_list_draws(view_instance_sets(ctx));
}

/// The depth pyramid row's state for the view being drawn, while the row
/// can run; null otherwise. Defined below the table.
const DepthPyramidView *current_depth_pyramid(FramePassSet &set,
                                              std::size_t view) noexcept;

/// Uploads the view's changed instance sets and culls them for its
/// camera, against its last frame's depth pyramid where it has one.
void run_instance_sets(FrameFlushContext &ctx) noexcept {
  InstanceOcclusion occlusion{};
  const DepthPyramidView *pyramid =
      current_depth_pyramid(ctx.backend.framePasses, ctx.backend.currentView);
  const bool occludes =
      ctx.backend.cvars.instanceOcclusion.get_bool(false) &&
      (pyramid != nullptr) &&
      depth_pyramid_occlusion(*pyramid, ctx.backend.view().renderedFrames,
                              *ctx.dev, &occlusion);
  flush_instance_set_pass(
      ctx, frame_pass_state<InstanceSetResources>(ctx.passState),
      *view_instance_sets(ctx), occludes ? &occlusion : nullptr);
}

constexpr FramePassLifecycle kInstanceSetState =
    make_frame_pass_lifecycle<InstanceSetResources, &init_instance_set_pass,
                              &resolve_instance_set_pass,
                              &release_instance_set_pass>();

/// Draws the cascade, spot and point maps of the families whose programs
/// and maps are there, the cascades with the instance sets the view draws.
void run_shadows(FrameFlushContext &ctx) noexcept {
  flush_shadow_passes(
      ctx, frame_pass_state<ShadowPrograms>(ctx.passState),
      draws_instance_sets(ctx) ? engine_instance_sets(ctx.backend) : nullptr);
}

/// Draws the deferred path's opaque, physically based batches into the
/// G-buffer, then the instance sets the set row culled.
void run_gbuffer(FrameFlushContext &ctx) noexcept {
  flush_gbuffer_pass(
      ctx, frame_pass_state<GBufferPassResources>(ctx.passState),
      draws_instance_sets(ctx) ? engine_instance_sets(ctx.backend) : nullptr);
}

constexpr FramePassLifecycle kGBufferState =
    make_frame_pass_lifecycle<GBufferPassResources, &init_gbuffer_pass,
                              &resolve_gbuffer_pass, &release_gbuffer_pass>();

const DecalDrawList *view_decals(const FrameFlushContext &ctx) noexcept {
  return (ctx.viewDesc != nullptr) ? ctx.viewDesc->decals : nullptr;
}

/// Decals draw only into the deferred path's G-buffer.
bool draws_decals(const FrameFlushContext &ctx) noexcept {
  return ctx.deferred && decal_list_draws(view_decals(ctx));
}

/// Covers the G-buffer's albedo with the view's decals.
void run_decals(FrameFlushContext &ctx) noexcept {
  flush_decal_pass(ctx, frame_pass_state<DecalPassResources>(ctx.passState),
                   *view_decals(ctx));
}

constexpr FramePassLifecycle kDecalState =
    make_frame_pass_lifecycle<DecalPassResources, &init_decal_pass,
                              &resolve_decal_pass, &release_decal_pass>();

/// Lights the G-buffer into the scene colour.
void run_deferred_lighting(FrameFlushContext &ctx) noexcept {
  flush_deferred_path(
      ctx, frame_pass_state<DeferredLightingResources>(ctx.passState),
      frame_pass_state<DeferredLightingViewTargets>(ctx.passViewState));
}

constexpr FramePassLifecycle kDeferredLightingState =
    with_frame_pass_view_state<DeferredLightingViewTargets,
                               &release_deferred_lighting_targets>(
        make_frame_pass_lifecycle<DeferredLightingResources,
                                  &init_deferred_lighting_pass,
                                  &resolve_deferred_lighting_pass,
                                  &release_deferred_lighting_pass>());

/// Clears the scene target and draws the view's opaque surfaces forward.
void run_forward_path(FrameFlushContext &ctx) noexcept {
  flush_forward_path(ctx, frame_pass_state<ForwardPrograms>(ctx.passState));
}

/// The forward programs, the forward path row's state: required, since no
/// surface draws forward without the physically-based program.
constexpr FramePassLifecycle kForwardState = required_frame_pass(
    make_frame_pass_lifecycle<ForwardPrograms, &init_forward_programs,
                              &resolve_forward_programs,
                              &release_forward_programs>());

/// The rows that draw through the forward path row's programs. Captures
/// draw the instance sets the view culled, through the forward list
/// program.
void run_scene_captures(FrameFlushContext &ctx) noexcept {
  if (const ForwardPrograms *programs = engine_forward_programs(ctx.backend)) {
    const bool sets = draws_instance_sets(ctx) &&
                      (programs->listProgram != kInvalidDeviceProgram);
    flush_scene_captures(ctx, *programs,
                         sets ? engine_instance_sets(ctx.backend) : nullptr);
  }
}

void run_forward_over(FrameFlushContext &ctx) noexcept {
  if (const ForwardPrograms *programs = engine_forward_programs(ctx.backend)) {
    flush_forward_over_pass(ctx, *programs);
  }
}

/// The deferred path's rows, which engine_deferred_available finds them
/// by.
constexpr const char *kGBufferRow = "g-buffer";
constexpr const char *kDeferredPathRow = "deferred path";
/// The forward path row, whose state engine_forward_programs finds.
constexpr const char *kForwardPathRow = "forward path";
/// The instance-set row, whose state engine_instance_sets finds.
constexpr const char *kInstanceSetRow = "instance sets";
bool is_forward(const FrameFlushContext &ctx) noexcept { return !ctx.deferred; }

/// The view's opaque depth reduced for its next frame's instance cull,
/// while it draws instance sets and r_instance_occlusion is on.
bool builds_depth_pyramid(const FrameFlushContext &ctx) noexcept {
  return draws_instance_sets(ctx) && depth_pyramid_wanted(ctx);
}

void run_depth_pyramid(FrameFlushContext &ctx) noexcept {
  flush_depth_pyramid_pass(
      ctx, frame_pass_state<DepthPyramidProgram>(ctx.passState),
      frame_pass_state<DepthPyramidView>(ctx.passViewState));
}

constexpr FramePassLifecycle kDepthPyramidState =
    with_frame_pass_view_state<DepthPyramidView, &release_depth_pyramid_view>(
        make_frame_pass_lifecycle<DepthPyramidProgram, &init_depth_pyramid_pass,
                                  &resolve_depth_pyramid_pass,
                                  &release_depth_pyramid_pass>());

/// The depth pyramid row, whose view state the instance-set row reads.
constexpr const char *kDepthPyramidRow = "depth pyramid";
bool occludes(const FrameFlushContext &ctx) noexcept {
  return ctx.deferred &&
         ssao_active(frame_pass_state<SsaoPassResources>(ctx.passState), ctx);
}

/// Estimates each pixel's ambient occlusion from the G-buffer.
void run_ssao(FrameFlushContext &ctx) noexcept {
  ctx.ambientOcclusion =
      flush_ssao_pass(ctx, frame_pass_state<SsaoPassResources>(ctx.passState));
}

constexpr FramePassLifecycle kSsaoState =
    make_frame_pass_lifecycle<SsaoPassResources, &init_ssao_pass,
                              &resolve_ssao_pass, &release_ssao_pass>();

bool draws_overlays(const FrameFlushContext &ctx) noexcept {
  return (ctx.viewDesc == nullptr) || ctx.viewDesc->drawOverlays;
}

/// Draws the frame's debug primitives over the scene and ages them.
void run_debug_overlay(FrameFlushContext &ctx) noexcept {
  flush_debug_overlay_pass(
      ctx, frame_pass_state<DebugOverlayPassResources>(ctx.passState));
}

constexpr FramePassLifecycle kDebugOverlayState = make_frame_pass_lifecycle<
    DebugOverlayPassResources, &init_debug_overlay_pass,
    &resolve_debug_overlay_pass, &release_debug_overlay_pass>();

void run_particles(FrameFlushContext &ctx) noexcept {
  flush_particle_pass(
      ctx, frame_pass_state<ParticlePassResources>(ctx.passState),
      (ctx.viewDesc != nullptr) ? ctx.viewDesc->particles : nullptr,
      ctx.deferred);
}

constexpr FramePassLifecycle kParticleState =
    make_frame_pass_lifecycle<ParticlePassResources, &init_particle_pass,
                              &resolve_particle_pass, &release_particle_pass>();
const ViewPostSettings *view_post(const FrameFlushContext &ctx) noexcept {
  return (ctx.viewDesc != nullptr) ? ctx.viewDesc->post : nullptr;
}

/// The view's motion this frame. The pass runs every frame to keep its
/// camera current, and draws only while a later pass reads its velocity.
void run_velocity(FrameFlushContext &ctx) noexcept {
  ctx.motion = flush_velocity_pass(
      ctx, frame_pass_state<VelocityPassResources>(ctx.passState),
      frame_pass_state<VelocityViewTarget>(ctx.passViewState),
      (ctx.readLater & kVelocity) != 0U);
}

constexpr FramePassLifecycle kVelocityState =
    with_frame_pass_view_state<VelocityViewTarget, &release_velocity_target>(
        make_frame_pass_lifecycle<VelocityPassResources, &init_velocity_pass,
                                  &resolve_velocity_pass,
                                  &release_velocity_pass>());

bool resolves_temporally(const FrameFlushContext &ctx) noexcept {
  return taa_active(frame_pass_state<TaaPassResources>(ctx.passState),
                    ctx.backend);
}

/// The image the post passes start from: the scene resolved by temporal
/// AA through this frame's velocity.
void run_temporal_aa(FrameFlushContext &ctx) noexcept {
  ctx.postInput = flush_taa_pass(
      ctx, frame_pass_state<TaaPassResources>(ctx.passState),
      frame_pass_state<TaaViewHistory>(ctx.passViewState), ctx.motion.velocity);
  ctx.temporallyResolved = ctx.postInput != kInvalidDeviceTexture;
}

constexpr FramePassLifecycle kTaaState =
    with_frame_pass_view_state<TaaViewHistory, &release_taa_history>(
        make_frame_pass_lifecycle<TaaPassResources, &init_taa_pass,
                                  &resolve_taa_pass, &release_taa_pass>());

bool blurs_depth(const FrameFlushContext &ctx) noexcept {
  return dof_active(frame_pass_state<DofPassResources>(ctx.passState),
                    view_post(ctx));
}

/// Gives the resolved image its depth of field.
void run_dof(FrameFlushContext &ctx) noexcept {
  ctx.postInput =
      flush_dof_pass(ctx, frame_pass_state<DofPassResources>(ctx.passState),
                     frame_pass_state<DofViewTargets>(ctx.passViewState),
                     view_post(ctx), post_chain_input(ctx));
}

constexpr FramePassLifecycle kDofState =
    with_frame_pass_view_state<DofViewTargets, &release_dof_targets>(
        make_frame_pass_lifecycle<DofPassResources, &init_dof_pass,
                                  &resolve_dof_pass, &release_dof_pass>());

bool blurs_motion(const FrameFlushContext &ctx) noexcept {
  return motion_blur_active(
      frame_pass_state<MotionBlurPassResources>(ctx.passState), view_post(ctx));
}

/// Smears the resolved image along the frame's motion.
void run_motion_blur(FrameFlushContext &ctx) noexcept {
  ctx.postInput = flush_motion_blur_pass(
      ctx, frame_pass_state<MotionBlurPassResources>(ctx.passState),
      frame_pass_state<MotionBlurViewTargets>(ctx.passViewState),
      view_post(ctx), post_chain_input(ctx));
}

constexpr FramePassLifecycle kMotionBlurState = with_frame_pass_view_state<
    MotionBlurViewTargets, &release_motion_blur_targets>(
    make_frame_pass_lifecycle<MotionBlurPassResources, &init_motion_blur_pass,
                              &resolve_motion_blur_pass,
                              &release_motion_blur_pass>());
bool blooms(const FrameFlushContext &ctx) noexcept {
  return bloom_active(frame_pass_state<BloomPassResources>(ctx.passState), ctx);
}

/// Keeps the bright part of the resolved image, blurred, for the tonemap.
void run_bloom(FrameFlushContext &ctx) noexcept {
  ctx.bloom =
      flush_bloom_pass(ctx, frame_pass_state<BloomPassResources>(ctx.passState),
                       frame_pass_state<BloomViewTargets>(ctx.passViewState));
}

constexpr FramePassLifecycle kBloomState =
    with_frame_pass_view_state<BloomViewTargets, &release_bloom_targets>(
        make_frame_pass_lifecycle<BloomPassResources, &init_bloom_pass,
                                  &resolve_bloom_pass, &release_bloom_pass>());

/// Adapts the view's exposure to its image, or marks it unadapted on a
/// frame that does not, so it restarts from that frame's scene.
void run_auto_exposure(FrameFlushContext &ctx) noexcept {
  ctx.exposure = flush_auto_exposure_pass(
      ctx, frame_pass_state<AutoExposurePassResources>(ctx.passState),
      frame_pass_state<AutoExposureViewTargets>(ctx.passViewState));
}

constexpr FramePassLifecycle kAutoExposureState =
    with_frame_pass_view_state<AutoExposureViewTargets,
                               &release_auto_exposure_targets>(
        make_frame_pass_lifecycle<
            AutoExposurePassResources, &init_auto_exposure_pass,
            &resolve_auto_exposure_pass, &release_auto_exposure_pass>());

/// Maps the view's HDR image to its LDR final target.
void run_tonemap(FrameFlushContext &ctx) noexcept {
  flush_tonemap_pass(ctx, frame_pass_state<TonemapPassResources>(ctx.passState),
                     view_post(ctx));
}

constexpr FramePassLifecycle kTonemapState = required_frame_pass(
    make_frame_pass_lifecycle<TonemapPassResources, &init_tonemap_pass,
                              &resolve_tonemap_pass, &release_tonemap_pass>());

bool anti_aliases(const FrameFlushContext &ctx) noexcept {
  return fxaa_active(frame_pass_state<FxaaPassResources>(ctx.passState), ctx);
}

/// Smooths the tonemapped image's edges, drawing it into the scene colour.
void run_fxaa(FrameFlushContext &ctx) noexcept {
  flush_fxaa_pass(ctx, frame_pass_state<FxaaPassResources>(ctx.passState));
}

constexpr FramePassLifecycle kFxaaState =
    make_frame_pass_lifecycle<FxaaPassResources, &init_fxaa_pass,
                              &resolve_fxaa_pass, &release_fxaa_pass>();

/// Draws the view's overlay layers over its finished image.
void run_overlay(FrameFlushContext &ctx) noexcept {
  static_cast<void>(flush_overlay_pass(
      ctx, frame_pass_state<OverlayPassResources>(ctx.passState)));
}

constexpr FramePassLifecycle kOverlayState =
    make_frame_pass_lifecycle<OverlayPassResources, &init_overlay_pass,
                              &resolve_overlay_pass, &release_overlay_pass>();

/// Only the Game view owns the back buffer; another view's image stays in
/// its own targets for the editor to draw.
void run_present(FrameFlushContext &ctx) noexcept {
  present_view(ctx, frame_pass_state<PresentProgram>(ctx.passState));
}

/// The present blit, the present row's state. Not required: without it
/// only player mode loses its present, and the row still clears the back
/// buffer for the editor overlay.
constexpr FramePassLifecycle kPresentState =
    make_frame_pass_lifecycle<PresentProgram, &init_present_program,
                              &resolve_present_program,
                              &release_present_program>();

/// The present row, whose state engine_present_program finds.
constexpr const char *kPresentRow = "present";

// Scene captures render forward-lit offscreen and read the shadow maps,
// so they run after the shadows and before the main passes, whose shadow
// and tile state they must not disturb.
constexpr std::array<FramePass, 23> kEnginePasses{{
    {kInstanceSetRow, 0U, 0U, &draws_instance_sets, &run_instance_sets,
     kInstanceSetState},
    {"shadows", 0U, kShadowMaps, nullptr, &run_shadows, kShadowState},
    {"scene captures", kShadowMaps, 0U, &is_game_view, &run_scene_captures},
    {kGBufferRow, 0U, kGBuffer, &is_deferred, &run_gbuffer, kGBufferState},
    {"decals", kGBuffer, kGBuffer, &draws_decals, &run_decals, kDecalState},
    {"ssao", kGBuffer, kAmbientOcclusion, &occludes, &run_ssao, kSsaoState},
    {kDeferredPathRow, kShadowMaps | kGBuffer | kAmbientOcclusion,
     kSceneColor | kSceneDepth, &is_deferred, &run_deferred_lighting,
     kDeferredLightingState},
    {kForwardPathRow, kShadowMaps, kSceneColor | kSceneDepth, &is_forward,
     &run_forward_path, kForwardState},
    {"sky", kSceneDepth, kSceneColor, &sky_drawn, &flush_sky_pass},
    {"forward over", kShadowMaps | kSceneDepth, kSceneColor | kSceneDepth,
     &draws_forward_over, &run_forward_over},
    {kDepthPyramidRow, kSceneDepth, 0U, &builds_depth_pyramid,
     &run_depth_pyramid, kDepthPyramidState},
    {"particles", kSceneDepth, kSceneColor, nullptr, &run_particles,
     kParticleState},
    {"debug overlay", kSceneDepth, kSceneColor, &draws_overlays,
     &run_debug_overlay, kDebugOverlayState},
    {"velocity", kSceneDepth, kVelocity, nullptr, &run_velocity,
     kVelocityState},
    {kTemporalAaRow, kSceneColor | kSceneDepth | kVelocity, kPostInput,
     &resolves_temporally, &run_temporal_aa, kTaaState},
    {"depth of field", kPostInput | kSceneDepth, kPostInput, &blurs_depth,
     &run_dof, kDofState},
    {"motion blur", kPostInput | kVelocity, kPostInput, &blurs_motion,
     &run_motion_blur, kMotionBlurState},
    {"bloom", kPostInput, kBloom, &blooms, &run_bloom, kBloomState},
    {"auto exposure", kPostInput, kExposure, nullptr, &run_auto_exposure,
     kAutoExposureState},
    {"tonemap", kPostInput | kBloom | kExposure, kFinalColor, nullptr,
     &run_tonemap, kTonemapState},
    {"fxaa", kFinalColor, kFinalColor, &anti_aliases, &run_fxaa, kFxaaState},
    {"overlay", kFinalColor, kFinalColor, nullptr, &run_overlay, kOverlayState},
    {kPresentRow, kFinalColor, 0U, &is_game_view, &run_present, kPresentState},
}};

/// Where the row named `name` sits in the table; past the end for none.
constexpr std::size_t row_index(const char *name) noexcept {
  for (std::size_t i = 0U; i < kEnginePasses.size(); ++i) {
    if (std::string_view(kEnginePasses[i].name) == name) {
      return i;
    }
  }
  return kEnginePasses.size();
}

constexpr std::size_t kTemporalAaIndex = row_index(kTemporalAaRow);
constexpr std::size_t kGBufferIndex = row_index(kGBufferRow);
constexpr std::size_t kDeferredPathIndex = row_index(kDeferredPathRow);
constexpr std::size_t kForwardPathIndex = row_index(kForwardPathRow);
constexpr std::size_t kInstanceSetIndex = row_index(kInstanceSetRow);
constexpr std::size_t kDepthPyramidIndex = row_index(kDepthPyramidRow);
static_assert(kDepthPyramidIndex > kInstanceSetIndex,
              "a view's cull reads the pyramid its previous frame built");
constexpr std::size_t kPresentIndex = row_index(kPresentRow);
static_assert(kPresentIndex < kEnginePasses.size(),
              "the suites that blit to the back buffer read the present "
              "row's state");
static_assert(kForwardPathIndex < kEnginePasses.size(),
              "the rows that draw forward read the forward path row's state");
static_assert((kGBufferIndex < kEnginePasses.size()) &&
                  (kDeferredPathIndex < kEnginePasses.size()),
              "the frame setup reads the deferred rows' availability");
static_assert(kTemporalAaIndex < kEnginePasses.size(),
              "the frame setup reads the temporal AA row's state");

/// Row `index`'s state, constructed as a `State` when `set` was built,
/// while the row can run; null before the set is built or while the row
/// is unavailable.
template <typename State>
const State *available_row_state(const FramePassSet &set,
                                 std::size_t index) noexcept {
  if (!set.initialized || !set.available[index]) {
    return nullptr;
  }
  return std::launder(static_cast<const State *>(
      static_cast<const void *>(set.storage.data() + set.offsets[index])));
}

const DepthPyramidView *current_depth_pyramid(FramePassSet &set,
                                              std::size_t view) noexcept {
  if (!set.initialized || !set.available[kDepthPyramidIndex]) {
    return nullptr;
  }
  const void *state = frame_pass_set_view_state(set, kDepthPyramidIndex, view);
  return (state != nullptr)
             ? std::launder(static_cast<const DepthPyramidView *>(state))
             : nullptr;
}

} // namespace

std::span<const FramePass> engine_frame_passes() noexcept {
  return kEnginePasses;
}

const ForwardPrograms *
engine_forward_programs(const BackendState &backend) noexcept {
  return available_row_state<ForwardPrograms>(backend.framePasses,
                                              kForwardPathIndex);
}

ForwardPrograms *engine_forward_programs(BackendState &backend) noexcept {
  FramePassSet &set = backend.framePasses;
  if (!set.initialized || !set.available[kForwardPathIndex]) {
    return nullptr;
  }
  return std::launder(static_cast<ForwardPrograms *>(
      frame_pass_set_state(set, kForwardPathIndex)));
}

const InstanceSetResources *
engine_instance_sets(const BackendState &backend) noexcept {
  return available_row_state<InstanceSetResources>(backend.framePasses,
                                                   kInstanceSetIndex);
}

bool renderer_draws_instance_sets() noexcept {
  const BackendState &backend = backend_state();
  const GBufferPassResources *gbuffer =
      available_row_state<GBufferPassResources>(backend.framePasses,
                                                kGBufferIndex);
  const ForwardPrograms *forward = engine_forward_programs(backend);
  // The deferred path draws them into its G-buffer, the forward path with
  // the forward list program the scene captures and probes draw with too.
  const bool gbufferDraws =
      (gbuffer != nullptr) && (gbuffer->listProgram != kInvalidDeviceProgram);
  return backend.cvars.instanceSets.get_bool(true) &&
         (engine_instance_sets(backend) != nullptr) &&
         (gbufferDraws || !view_uses_deferred(backend)) &&
         (forward != nullptr) &&
         (forward->listProgram != kInvalidDeviceProgram);
}

const PresentProgram *
engine_present_program(const BackendState &backend) noexcept {
  return available_row_state<PresentProgram>(backend.framePasses,
                                             kPresentIndex);
}

bool engine_deferred_available(const BackendState &backend) noexcept {
  const FramePassSet &set = backend.framePasses;
  return set.initialized && set.available[kGBufferIndex] &&
         set.available[kDeferredPathIndex];
}

math::Vec2 engine_view_jitter(BackendState &backend, int width,
                              int height) noexcept {
  FramePassSet &set = backend.framePasses;
  if (!set.initialized || !set.available[kTemporalAaIndex]) {
    return math::Vec2{};
  }
  const void *pass = frame_pass_set_state(set, kTemporalAaIndex);
  const void *history =
      frame_pass_set_view_state(set, kTemporalAaIndex, backend.currentView);
  if ((pass == nullptr) || (history == nullptr)) {
    return math::Vec2{};
  }
  return taa_view_jitter(*static_cast<const TaaPassResources *>(pass),
                         *static_cast<const TaaViewHistory *>(history), backend,
                         width, height);
}

} // namespace engine::renderer

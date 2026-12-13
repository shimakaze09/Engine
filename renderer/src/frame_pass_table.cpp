// Implements the engine's table of a view's passes (frame_pass.h): which
// resources each reads and writes, when it runs, and the state it owns.
// Kept apart from the table's mechanism, which links without the passes'
// bodies.

#include "frame_pass.h"

#include "auto_exposure_pass.h"
#include "bloom_pass.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_post_resources.h"
#include "dof_pass.h"
#include "fxaa_pass.h"
#include "motion_blur_pass.h"
#include "particle_pass.h"
#include "ssao_pass.h"
#include "taa_pass.h"
#include "velocity_pass.h"

#include <array>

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

bool is_game_view(const FrameFlushContext &ctx) noexcept {
  return ctx.ownsBackBuffer;
}
bool is_deferred(const FrameFlushContext &ctx) noexcept { return ctx.deferred; }
bool is_forward(const FrameFlushContext &ctx) noexcept { return !ctx.deferred; }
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

/// The image the post passes start from: the scene resolved by temporal
/// AA through this frame's velocity. The velocity pass runs every frame to
/// keep its camera current, and draws only while temporal AA or a later
/// pass will read it.
void run_scene_resolve(FrameFlushContext &ctx) noexcept {
  ctx.motion = flush_velocity_pass(
      ctx, taa_active(ctx.backend) || ((ctx.readLater & kVelocity) != 0U));
  ctx.postInput = flush_taa_pass(ctx, ctx.motion.velocity);
  ctx.temporallyResolved = ctx.postInput != kInvalidDeviceTexture;
}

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

void run_post_chain(FrameFlushContext &ctx) noexcept {
  flush_post_chain(ctx, view_post(ctx));
}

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

/// Only the Game view owns the back buffer; another view's image stays in
/// its own targets for the editor to draw.
void run_present(FrameFlushContext &ctx) noexcept { present_view(ctx); }

// Scene captures render forward-lit offscreen and read the shadow maps,
// so they run after the shadows and before the main passes, whose shadow
// and tile state they must not disturb.
constexpr std::array<FramePass, 16> kEnginePasses{{
    {"shadows", 0U, kShadowMaps, nullptr, &flush_shadow_passes},
    {"scene captures", kShadowMaps, 0U, &is_game_view, &flush_scene_captures},
    {"g-buffer", 0U, kGBuffer, &is_deferred, &flush_gbuffer_pass},
    {"ssao", kGBuffer, kAmbientOcclusion, &occludes, &run_ssao, kSsaoState},
    {"deferred path", kShadowMaps | kGBuffer | kAmbientOcclusion,
     kSceneColor | kSceneDepth, &is_deferred, &flush_deferred_path},
    {"forward path", kShadowMaps, kSceneColor | kSceneDepth, &is_forward,
     &flush_forward_path},
    {"particles", kSceneDepth, kSceneColor, nullptr, &run_particles,
     kParticleState},
    {"debug overlay", kSceneDepth, kSceneColor, &draws_overlays,
     &flush_debug_overlay},
    {"scene resolve", kSceneColor | kSceneDepth, kPostInput | kVelocity,
     nullptr, &run_scene_resolve},
    {"depth of field", kPostInput | kSceneDepth, kPostInput, &blurs_depth,
     &run_dof, kDofState},
    {"motion blur", kPostInput | kVelocity, kPostInput, &blurs_motion,
     &run_motion_blur, kMotionBlurState},
    {"bloom", kPostInput, kBloom, &blooms, &run_bloom, kBloomState},
    {"auto exposure", kPostInput, kExposure, nullptr, &run_auto_exposure,
     kAutoExposureState},
    {"post chain", kPostInput | kBloom | kExposure, kFinalColor, nullptr,
     &run_post_chain},
    {"fxaa", kFinalColor, kFinalColor, &anti_aliases, &run_fxaa, kFxaaState},
    {"present", kFinalColor, 0U, &is_game_view, &run_present},
}};

} // namespace

std::span<const FramePass> engine_frame_passes() noexcept {
  return kEnginePasses;
}

} // namespace engine::renderer

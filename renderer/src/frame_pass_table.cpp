// Implements the engine's table of a view's passes (frame_pass.h): which
// resources each reads and writes, when it runs, and the state it owns.
// Kept apart from the table's mechanism, which links without the passes'
// bodies.

#include "frame_pass.h"

#include "command_buffer_flush_internal.h"
#include "dof_pass.h"
#include "motion_blur_pass.h"
#include "particle_pass.h"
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
constexpr FrameResourceSet kSceneColor =
    frame_resource_bit(FrameResource::SceneColor);
constexpr FrameResourceSet kSceneDepth =
    frame_resource_bit(FrameResource::SceneDepth);
constexpr FrameResourceSet kPostInput =
    frame_resource_bit(FrameResource::PostInput);
constexpr FrameResourceSet kFinalColor =
    frame_resource_bit(FrameResource::FinalColor);

bool is_game_view(const FrameFlushContext &ctx) noexcept {
  return ctx.ownsBackBuffer;
}
bool is_deferred(const FrameFlushContext &ctx) noexcept { return ctx.deferred; }
bool is_forward(const FrameFlushContext &ctx) noexcept { return !ctx.deferred; }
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
/// The image the post chain starts from: the scene resolved by temporal
/// AA through this frame's velocity, given its depth of field, then its
/// motion blur. The velocity pass runs every frame to keep its camera
/// current, and draws only while a pass will read it.
void run_scene_resolve(FrameFlushContext &ctx) noexcept {
  const ViewPostSettings *post =
      (ctx.viewDesc != nullptr) ? ctx.viewDesc->post : nullptr;
  const ViewMotion motion = flush_velocity_pass(
      ctx, taa_active(ctx.backend) ||
               motion_blur_active(ctx.backend.motionBlur, post));
  const DeviceTextureHandle focused =
      flush_dof_pass(ctx, post, flush_taa_pass(ctx, motion.velocity));
  ctx.postInput = flush_motion_blur_pass(ctx, post, motion, focused);
}
void run_post_chain(FrameFlushContext &ctx) noexcept {
  flush_post_chain(ctx,
                   (ctx.viewDesc != nullptr) ? ctx.viewDesc->post : nullptr);
}

// Scene captures render forward-lit offscreen and read the shadow maps,
// so they run after the shadows and before the main passes, whose shadow
// and tile state they must not disturb.
constexpr std::array<FramePass, 8> kEnginePasses{{
    {"shadows", 0U, kShadowMaps, nullptr, &flush_shadow_passes},
    {"scene captures", kShadowMaps, 0U, &is_game_view, &flush_scene_captures},
    {"deferred path", kShadowMaps, kGBuffer | kSceneColor | kSceneDepth,
     &is_deferred, &flush_deferred_path},
    {"forward path", kShadowMaps, kSceneColor | kSceneDepth, &is_forward,
     &flush_forward_path},
    {"particles", kSceneDepth, kSceneColor, nullptr, &run_particles,
     kParticleState},
    {"debug overlay", kSceneDepth, kSceneColor, &draws_overlays,
     &flush_debug_overlay},
    {"scene resolve", kSceneColor | kSceneDepth, kPostInput, nullptr,
     &run_scene_resolve},
    {"post chain", kPostInput, kFinalColor, nullptr, &run_post_chain},
}};

} // namespace

std::span<const FramePass> engine_frame_passes() noexcept {
  return kEnginePasses;
}

} // namespace engine::renderer

// Implements the frame's pass records declared in frame_pass.h: the
// engine's table of a view's passes, its check and its run.

#include "frame_pass.h"

#include "command_buffer_flush_internal.h"
#include "dof_pass.h"
#include "motion_blur_pass.h"
#include "particle_pass.h"
#include "taa_pass.h"
#include "velocity_pass.h"

#include <array>
#include <cstdio>

#include "engine/core/logging.h"
#include "engine/renderer/command_buffer.h"

namespace engine::renderer {

namespace {

constexpr FrameResourceSet kShadowMaps =
    frame_resource_bit(FrameResource::ShadowMaps);
constexpr FrameResourceSet kGBuffer = frame_resource_bit(FrameResource::GBuffer);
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
  flush_particle_pass(ctx,
                      (ctx.viewDesc != nullptr) ? ctx.viewDesc->particles
                                                : nullptr,
                      ctx.deferred);
}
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
    {"particles", kSceneDepth, kSceneColor, nullptr, &run_particles},
    {"debug overlay", kSceneDepth, kSceneColor, &draws_overlays,
     &flush_debug_overlay},
    {"scene resolve", kSceneColor | kSceneDepth, kPostInput, nullptr,
     &run_scene_resolve},
    {"post chain", kPostInput, kFinalColor, nullptr, &run_post_chain},
}};

} // namespace

const char *frame_resource_name(FrameResource resource) noexcept {
  switch (resource) {
  case FrameResource::ShadowMaps:
    return "shadow maps";
  case FrameResource::GBuffer:
    return "G-buffer";
  case FrameResource::SceneColor:
    return "scene colour";
  case FrameResource::SceneDepth:
    return "scene depth";
  case FrameResource::PostInput:
    return "post input";
  case FrameResource::FinalColor:
    return "final colour";
  case FrameResource::Count:
  default:
    return "unknown";
  }
}

std::size_t validate_frame_passes(std::span<const FramePass> passes) noexcept {
  std::size_t problems = 0U;
  FrameResourceSet written = 0U;
  for (const FramePass &pass : passes) {
    const char *name = (pass.name != nullptr) ? pass.name : "(unnamed)";
    char message[192] = {};
    if (pass.run == nullptr) {
      std::snprintf(message, sizeof(message),
                    "frame pass '%s' has no body to run", name);
      core::log_message(core::LogLevel::Error, "renderer", message);
      ++problems;
    }
    const FrameResourceSet unwritten = pass.reads & ~written;
    for (std::uint32_t bit = 0U; bit < 32U; ++bit) {
      if ((unwritten & (FrameResourceSet{1U} << bit)) == 0U) {
        continue;
      }
      std::snprintf(message, sizeof(message),
                    "frame pass '%s' reads the %s, which no earlier pass "
                    "writes",
                    name, frame_resource_name(static_cast<FrameResource>(bit)));
      core::log_message(core::LogLevel::Error, "renderer", message);
      ++problems;
    }
    written |= pass.writes;
  }
  return problems;
}

void run_frame_passes(std::span<const FramePass> passes,
                      FrameFlushContext &ctx) noexcept {
  for (const FramePass &pass : passes) {
    if ((pass.run != nullptr) &&
        ((pass.enabled == nullptr) || pass.enabled(ctx))) {
      pass.run(ctx);
    }
  }
}

std::span<const FramePass> engine_frame_passes() noexcept {
  return kEnginePasses;
}

} // namespace engine::renderer

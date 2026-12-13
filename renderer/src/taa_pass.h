// Declares the temporal anti-aliasing pass: its setup, reload and
// release, the sub-pixel jitter a view's projection takes each frame while
// it runs, and the resolve the post chain starts with, which blends the
// frame into the view's history and hands the result on in place of the
// scene colour. History is found through each pixel's velocity where the
// velocity pass wrote one (velocity_pass.h), elsewhere by reprojecting its
// depth through the camera's motion, and is clipped to the current
// neighbourhood, so nothing that moves or goes leaves a trail.

#pragma once

#include <cstdint>

#include "taa_jitter.h"
#include "taa_pass_state.h"

#include "engine/math/vec2.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct BackendState;
struct FrameFlushContext;

/// Whether the pass runs this frame: it is available and r_taa is on.
bool taa_active(const BackendState &backend) noexcept;

/// The jitter the current view's projection takes this frame: its
/// history's sequence position while the pass runs, else zero.
math::Vec2 current_view_jitter(const BackendState &backend, int width,
                               int height) noexcept;

/// Loads the program and resolves its parameters, and registers r_taa.
/// Soft-fail: a missing piece leaves the pass unavailable and logs why.
void init_taa_pass(TaaPassResources &pass, const RenderDevice *dev) noexcept;

/// Re-reads the program and its parameters after a shader reload; false
/// when a required parameter is gone.
bool resolve_taa_pass_program(TaaPassResources &pass,
                              const RenderDevice *dev) noexcept;

/// Destroys the program; each view's history goes with
/// release_taa_history.
void release_taa_pass(TaaPassResources &pass) noexcept;

/// Destroys one view's history targets.
void release_taa_history(TaaViewHistory &history,
                         const RenderDevice *dev) noexcept;

/// The resolve: blends the view's scene colour into its history, read
/// through this frame's `velocity` where it holds one (invalid: depth
/// alone), and returns the resolve, for the post passes to read in place
/// of the scene colour; returns invalid, and marks the history stale, when
/// the pass is not active or its targets cannot be created, so nothing
/// mistakes the scene colour for a resolved frame. Render thread;
/// allocates device targets only when the drawable size changes.
DeviceTextureHandle flush_taa_pass(FrameFlushContext &ctx,
                                   DeviceTextureHandle velocity) noexcept;

} // namespace engine::renderer

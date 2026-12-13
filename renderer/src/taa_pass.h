// Declares the temporal anti-aliasing pass: its setup, reload and
// release, which the frame pass set runs on the program it keeps for the
// pass, the sub-pixel jitter a view's projection takes each frame while
// it runs, and the resolve the post passes start with, which blends the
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
/// Cannot fail.
bool taa_active(const TaaPassResources &pass,
                const BackendState &backend) noexcept;

/// The jitter a view's projection takes this frame, from its `history`'s
/// sequence position while the pass runs, else zero. Cannot fail.
math::Vec2 taa_view_jitter(const TaaPassResources &pass,
                           const TaaViewHistory &history,
                           const BackendState &backend, int width,
                           int height) noexcept;

/// Loads the program and resolves its parameters. Soft-fail: a missing
/// piece leaves the pass unavailable, logs why and returns false.
bool init_taa_pass(TaaPassResources &pass, const RenderDevice *dev) noexcept;

/// Re-reads the program and its parameters after a shader reload; false,
/// with the pass unavailable, when a required parameter is gone.
bool resolve_taa_pass(TaaPassResources &pass, const RenderDevice *dev) noexcept;

/// Destroys the program; each view's history goes with
/// release_taa_history.
void release_taa_pass(TaaPassResources &pass, const RenderDevice *dev) noexcept;

/// Destroys one view's history targets.
void release_taa_history(TaaViewHistory &history,
                         const RenderDevice *dev) noexcept;

/// The resolve, through `pass` into the view's `history`: blends the
/// view's scene colour into it, read through this frame's `velocity` where
/// it holds one (invalid: depth alone), and returns the resolve, for the
/// post passes to read in place of the scene colour; returns invalid, and
/// marks the history stale, when its targets cannot be created, so nothing
/// mistakes the scene colour for a resolved frame. A history the pass did
/// not resolve the view's previous frame into starts afresh. Render
/// thread; allocates device targets only when the drawable size changes.
DeviceTextureHandle flush_taa_pass(FrameFlushContext &ctx,
                                   const TaaPassResources &pass,
                                   TaaViewHistory &history,
                                   DeviceTextureHandle velocity) noexcept;

} // namespace engine::renderer

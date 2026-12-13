// Declares the velocity pass: its setup, reload and release, and the
// pass itself, which draws each opaque draw that moved since its view's
// previous frame (render prep marks it with kPassVelocity) into the view's
// velocity target: an RGBA16F texel's .xy is the surface's screen-space
// motion in uv and its .z is 1 where the pass wrote one, 0 (the clear)
// elsewhere. Temporal AA reads the previous resolve through that motion
// where the pass wrote it, and reprojects the pixel's depth through the
// camera's motion everywhere else, which is the whole of a still
// surface's motion.
//
// Left to the depth reprojection: foliage, whose wind sway the pass does
// not replay; alpha-masked surfaces, whose cut-outs it would fill; and
// the change of a skinned mesh's pose, since the pass poses both frames
// with this frame's palette and so carries only its model matrix's
// motion.

#pragma once

#include "velocity_pass_state.h"

#include "engine/math/mat4.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the rigid and skinned programs and resolves their parameters.
/// Soft-fail: without the rigid program the pass is unavailable, and the
/// reason is logged.
void init_velocity_pass(VelocityPassResources &pass,
                        const RenderDevice *dev) noexcept;

/// Re-reads both programs and their parameters after a shader reload;
/// true while the rigid program resolves, which is what the pass needs.
bool resolve_velocity_pass_programs(VelocityPassResources &pass,
                                    const RenderDevice *dev) noexcept;

/// Destroys both programs; each view's target goes with
/// release_velocity_target.
void release_velocity_pass(VelocityPassResources &pass) noexcept;

/// Destroys one view's target.
void release_velocity_target(VelocityViewTarget &target,
                             const RenderDevice *dev) noexcept;

/// When `wanted` (a pass reads velocity this frame) and the view has a
/// frame before this one: clears its velocity target to zero (no velocity
/// written), draws its moved opaque draws into it, from that
/// frame's unjittered view-projection to this frame's, and returns the
/// target's texture. Otherwise, or when the pass is unavailable or the
/// device cannot create the target, returns invalid and the reader
/// reprojects depth alone. Either way it records this frame's camera for
/// the next. Render thread, once per flushed view; allocates device
/// targets only when the drawable size changes.
DeviceTextureHandle flush_velocity_pass(FrameFlushContext &ctx,
                                        bool wanted) noexcept;

} // namespace engine::renderer

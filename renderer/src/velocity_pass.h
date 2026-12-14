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
// An alpha-mask surface draws through a MASKED program, which discards
// its cut-outs against its opacity mask as the shadow casters do, so they
// keep the motion of what is seen through them.
//
// Swaying foliage draws too: render prep marks it as moved, and the pass
// sways its previous position by the view's previous frame's time.
//
// Left to the depth reprojection: the change of a skinned mesh's pose,
// since the pass poses both frames with this frame's palette and so
// carries only its model matrix's motion.

#pragma once

#include "velocity_pass_state.h"

#include "engine/math/mat4.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the rigid and skinned programs and resolves their parameters.
/// Always true: the pass records each view's camera for the passes that
/// read motion even without its programs, and `pass.available` says
/// whether it can draw. A missing program is logged.
bool init_velocity_pass(VelocityPassResources &pass,
                        const RenderDevice *dev) noexcept;

/// Re-reads both programs and their parameters after a shader reload,
/// leaving `pass.available` true while the rigid program resolves, which
/// is what drawing needs. Always true, as init_velocity_pass is.
bool resolve_velocity_pass(VelocityPassResources &pass,
                           const RenderDevice *dev) noexcept;

/// Destroys both programs; each view's target goes with
/// release_velocity_target.
void release_velocity_pass(VelocityPassResources &pass,
                           const RenderDevice *dev) noexcept;

/// Destroys one view's target.
void release_velocity_target(VelocityViewTarget &target,
                             const RenderDevice *dev) noexcept;

/// When `wanted` (a pass reads velocity this frame) and the view has a
/// frame before this one: clears the view's `target` to zero (no velocity
/// written) and draws its moved opaque draws into it through `pass`, from
/// that frame's unjittered view-projection to this frame's. Returns the
/// frame's motion: the target, or invalid when it was not drawn (not
/// wanted, the pass cannot draw or the device cannot create the target),
/// and the camera's reprojection. Either way it records this frame's
/// camera for the next. Render thread, once per flushed view; allocates
/// device targets only when the drawable size changes.
ViewMotion flush_velocity_pass(FrameFlushContext &ctx,
                               VelocityPassResources &pass,
                               VelocityViewTarget &target,
                               bool wanted) noexcept;

} // namespace engine::renderer

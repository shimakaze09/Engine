// Declares the motion blur pass: its setup, reload and release, which
// the frame pass set runs on the state and the per-view targets it keeps
// for the pass, and the flush that smears a view's image along each pixel's
// screen-space motion after the depth of field and ahead of bloom, as a film
// camera's open shutter smears what moves (McGuire et al. 2012's reconstruction
// filter). A pixel's motion is the velocity pass's where a moved mesh
// wrote one, else the camera's, reprojected from its depth.

#pragma once

#include "motion_blur_pass_state.h"
#include "velocity_pass.h"

#include "engine/renderer/render_device.h"
#include "engine/renderer/view_post.h"

namespace engine::renderer {

struct FrameFlushContext;

/// The tile the first stage reduces, in pixels; the tile shader loops over
/// the same count.
inline constexpr int kMotionBlurTilePixels = 16;
/// The longest smear the pass draws, in pixels: eight tiles, so the
/// neighbourhood stage's four rings reach every tile a smear can.
inline constexpr float kMotionBlurMaxPixels =
    8.0F * static_cast<float>(kMotionBlurTilePixels);

/// Loads the three programs and resolves their parameters. Soft-fail: a
/// missing piece leaves the pass unavailable, logs why and returns false.
bool init_motion_blur_pass(MotionBlurPassResources &pass,
                           const RenderDevice *dev) noexcept;

/// Re-reads the programs and their parameters after a shader reload;
/// false when a program or a required parameter is gone.
bool resolve_motion_blur_pass(MotionBlurPassResources &pass,
                              const RenderDevice *dev) noexcept;

/// Destroys the programs; each view's targets go with
/// release_motion_blur_targets.
void release_motion_blur_pass(MotionBlurPassResources &pass,
                              const RenderDevice *dev) noexcept;

/// Destroys one view's targets.
void release_motion_blur_targets(MotionBlurViewTargets &targets,
                                 const RenderDevice *dev) noexcept;

/// Whether the pass will blur this view: it is available and `post` turns
/// motion blur on. Cannot fail.
bool motion_blur_active(const MotionBlurPassResources &pass,
                        const ViewPostSettings *post) noexcept;

/// Smears `input`, the view's image so far, by `post`'s motion blur along
/// the frame's motion (ctx.motion), drawing through `pass` into the view's
/// `targets`, and returns the result for the post chain to read; returns
/// `input` itself when the pass is not active for the view, its motion is
/// not measured yet, this image does not follow on from the view's last
/// one (RenderViewResources::followsLastImage), or its targets cannot be
/// created. Render thread; allocates device targets only when the drawable
/// size changes.
DeviceTextureHandle flush_motion_blur_pass(FrameFlushContext &ctx,
                                           const MotionBlurPassResources &pass,
                                           MotionBlurViewTargets &targets,
                                           const ViewPostSettings *post,
                                           DeviceTextureHandle input) noexcept;

} // namespace engine::renderer

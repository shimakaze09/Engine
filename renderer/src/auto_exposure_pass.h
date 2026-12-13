// Declares the auto exposure pass: its setup, reload and release, which
// the frame pass set runs on the programs it keeps for the pass, and the
// flush that averages a view's log luminance down a mip chain and adapts
// last frame's exposure toward it on the GPU, for the tonemap to apply.
// Each view's chain and exposure targets are managed by
// ensure_auto_exposure_targets and release_auto_exposure_targets
// (command_buffer_post_resources.h).

#pragma once

#include "auto_exposure_pass_state.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the three programs and resolves their parameters. Soft-fail: a
/// missing piece leaves the pass unavailable, logs why and returns false.
bool init_auto_exposure_pass(AutoExposurePassResources &pass,
                             const RenderDevice *dev) noexcept;

/// Re-reads the programs and their parameters after a shader reload;
/// false, with the pass unavailable, when a program or a required
/// parameter is gone.
bool resolve_auto_exposure_pass(AutoExposurePassResources &pass,
                                const RenderDevice *dev) noexcept;

/// Destroys the programs; each view's targets go with
/// release_auto_exposure_targets.
void release_auto_exposure_pass(AutoExposurePassResources &pass,
                                const RenderDevice *dev) noexcept;

/// Adapts the view's exposure when the pass is available, r_auto_exposure
/// is on and the tonemap can read the result (its exposure texture and
/// switch parameters), and returns the 1x1 texture holding it; otherwise
/// marks `targets` as holding no adapted value, so a later frame starts
/// from its own scene, and returns invalid. Invalid too when the targets
/// cannot be created at the view's drawable size, which is then not tried
/// again until the size changes. Runs every frame for that reason. Render
/// thread; allocates device targets only when the size changes.
DeviceTextureHandle
flush_auto_exposure_pass(FrameFlushContext &ctx,
                         const AutoExposurePassResources &pass,
                         AutoExposureViewTargets &targets) noexcept;

} // namespace engine::renderer

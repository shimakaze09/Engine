// Declares the screen-space ambient occlusion pass: its setup, reload and
// release, which the frame pass set runs on the state it keeps for the
// pass, and the flush that estimates each pixel's occlusion from the
// G-buffer's depth and normals and blurs it, for the deferred lighting to
// darken ambient light by.

#pragma once

#include "ssao_pass_state.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the two programs, resolves their parameters, and builds the
/// kernel and the noise texture. Soft-fail: a missing piece leaves the
/// pass unavailable, logs why and returns false.
bool init_ssao_pass(SsaoPassResources &pass, const RenderDevice *dev) noexcept;

/// Re-reads the programs and their parameters after a shader reload;
/// false, with the pass unavailable, when a program or a required
/// parameter is gone or the noise texture never came up. The shaders are
/// kept, so a later reload that fixes them brings the pass back.
bool resolve_ssao_pass(SsaoPassResources &pass,
                       const RenderDevice *dev) noexcept;

/// Destroys the programs and the noise texture.
void release_ssao_pass(SsaoPassResources &pass,
                       const RenderDevice *dev) noexcept;

/// Whether the pass will run for `ctx`'s view: it is available and r_ssao
/// is on. Cannot fail.
bool ssao_active(const SsaoPassResources &pass,
                 const FrameFlushContext &ctx) noexcept;

/// Draws the view's occlusion from its G-buffer into its occlusion target
/// and blurs it into its blur target, and returns the blurred occlusion
/// for the deferred lighting. Render thread; allocates nothing.
DeviceTextureHandle flush_ssao_pass(FrameFlushContext &ctx,
                                    const SsaoPassResources &pass) noexcept;

} // namespace engine::renderer

// Declares the FXAA pass: its setup, reload and release, which the frame
// pass set runs on the program it keeps for the pass, and the flush that
// anti-aliases a view's tonemapped image, drawing the final target back
// into the scene colour, which then holds the view's image.

#pragma once

#include "fxaa_pass_state.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the program and resolves its parameters. Soft-fail: a missing
/// piece leaves the pass unavailable, logs why and returns false.
bool init_fxaa_pass(FxaaPassResources &pass, const RenderDevice *dev) noexcept;

/// Re-reads the program and its parameters after a shader reload; false,
/// with the pass unavailable, when the program or a parameter is gone.
/// The shader is kept, so a later reload that fixes it brings it back.
bool resolve_fxaa_pass(FxaaPassResources &pass,
                       const RenderDevice *dev) noexcept;

/// Destroys the program.
void release_fxaa_pass(FxaaPassResources &pass,
                       const RenderDevice *dev) noexcept;

/// Whether the pass may run for `ctx`'s view: it is available and r_fxaa
/// is on. Asked before the frame's passes run, so it cannot know whether
/// temporal AA will resolve the frame; the flush decides that. Cannot
/// fail.
bool fxaa_active(const FxaaPassResources &pass,
                 const FrameFlushContext &ctx) noexcept;

/// Draws the view's final target through FXAA into its scene colour and
/// records that the scene colour now holds the view's image; does
/// nothing on a frame temporal AA resolved (ctx.temporallyResolved),
/// which is already anti-aliased and which FXAA would only soften. Render
/// thread; allocates nothing.
void flush_fxaa_pass(FrameFlushContext &ctx,
                     const FxaaPassResources &pass) noexcept;

} // namespace engine::renderer

// Declares the overlay pass: its setup, reload and release, which the
// frame pass set runs on the program it keeps for the pass, and the flush
// that draws a view's overlay-layer draws (kPassOverlay) over its finished
// image, after the display transform, in their authored colour.

#pragma once

#include "overlay_pass_state.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the program and resolves its parameters. Soft-fail: a missing
/// piece leaves the pass unavailable, logs why and returns false.
bool init_overlay_pass(OverlayPassResources &pass,
                       const RenderDevice *dev) noexcept;

/// Re-reads the program and its parameters after a shader reload; false,
/// with the pass unavailable, when the program or a parameter is gone.
bool resolve_overlay_pass(OverlayPassResources &pass,
                          const RenderDevice *dev) noexcept;

/// Destroys the program.
void release_overlay_pass(OverlayPassResources &pass,
                          const RenderDevice *dev) noexcept;

/// Draws each draw of `ctx`'s auxiliary list that carries kPassOverlay
/// over the view's finished image, after the display transform and FXAA,
/// in list order, blended by its opacity in display space, with no depth
/// test: an overlay is drawn over the scene, never sorted into it, as a
/// screen-space UI canvas is. Returns how many it drew; none while the
/// pass is unavailable. Render thread; allocates nothing.
std::uint32_t flush_overlay_pass(FrameFlushContext &ctx,
                                 const OverlayPassResources &pass) noexcept;

} // namespace engine::renderer

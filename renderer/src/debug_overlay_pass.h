// Declares the debug overlay pass: its setup, reload and release, which
// the frame pass set runs on the state it keeps for the pass, and the
// flush that draws the frame's debug lines and wire spheres over the
// scene and ages every debug primitive by one frame.

#pragma once

#include "debug_overlay_pass_state.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the line program, resolves its parameter and creates the vertex
/// stream and the scratch. A missing piece leaves the pass unavailable and
/// logs why; it still returns true, because the pass's row must run every
/// frame to age the primitives. Cold, render thread; allocates.
bool init_debug_overlay_pass(DebugOverlayPassResources &pass,
                             const RenderDevice *dev) noexcept;

/// Re-reads the program and its parameter after a shader reload, making
/// the pass available again when they are back and its geometry exists;
/// returns true for the reason init does.
bool resolve_debug_overlay_pass(DebugOverlayPassResources &pass,
                                const RenderDevice *dev) noexcept;

/// Destroys the program, the vertex stream and the scratch.
void release_debug_overlay_pass(DebugOverlayPassResources &pass,
                                const RenderDevice *dev) noexcept;

/// Allocates the pass's scratch (DebugOverlayPassResources::lines and the
/// rest); false, with none of it held, when an allocation fails. Cold;
/// release_debug_overlay_scratch frees it.
bool allocate_debug_overlay_scratch(DebugOverlayPassResources &pass) noexcept;

/// Frees the pass's scratch and clears its pointers.
void release_debug_overlay_scratch(DebugOverlayPassResources &pass) noexcept;

/// Draws the frame's debug lines, and each wire sphere as three great
/// circles, into the scene colour, depth-tested, when the pass is
/// available; reports text primitives once, which nothing draws; then
/// ages every debug primitive by one frame, available or not. Render
/// thread; allocates nothing.
void flush_debug_overlay_pass(FrameFlushContext &ctx,
                              DebugOverlayPassResources &pass) noexcept;

} // namespace engine::renderer

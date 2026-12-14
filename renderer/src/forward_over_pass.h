// Declares the forward-over pass: what draws forward over the opaque
// scene and its sky, for both paths: the opaque runs the deferred path's
// G-buffer could not express, then every path's transparent tail.

#pragma once

namespace engine::renderer {

struct FrameFlushContext;
struct ForwardPrograms;

/// Whether the view has anything to draw forward over its opaque scene:
/// a transparent draw, or on the deferred path an opaque run of a shading
/// model the G-buffer does not express. Asked before the frame's passes
/// run. Cannot fail.
bool draws_forward_over(const FrameFlushContext &ctx) noexcept;

/// Draws, into the scene target over its depth (seeded from the G-buffer
/// on the deferred path), the deferred path's opaque runs of the models
/// the G-buffer does not express with depth written, then the transparent
/// tail alpha-blended with depth tested only, depth-sorted so each run
/// binds as found. Render thread; allocates nothing.
void flush_forward_over_pass(FrameFlushContext &ctx,
                             const ForwardPrograms &programs) noexcept;

} // namespace engine::renderer

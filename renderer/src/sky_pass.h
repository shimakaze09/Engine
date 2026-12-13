// Declares the sky pass: the selected sky model drawn into the scene
// colour behind the opaque surfaces, after the deferred or forward path
// and before the transparent tail, for both paths alike.

#pragma once

namespace engine::renderer {

struct FrameFlushContext;

/// Whether the view draws a sky this frame: the cubemap model with an
/// environment to show, or the Hosek or Preetham model with a program to
/// draw it. Asked before the frame's passes run. Cannot fail.
bool sky_drawn(const FrameFlushContext &ctx) noexcept;

/// Draws the view's sky into its scene colour where no opaque surface
/// is, in a view of its own. On the deferred path the scene target's
/// depth is seeded from the G-buffer first (seed_scene_depth), and with no
/// way to seed it the sky is not drawn, rather than drawn over the scene.
/// Render thread; allocates nothing.
void flush_sky_pass(FrameFlushContext &ctx) noexcept;

} // namespace engine::renderer

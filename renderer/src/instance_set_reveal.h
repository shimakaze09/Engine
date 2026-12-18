// Declares the second phase of the camera's two-phase occlusion cull of
// GPU instance sets, as Nanite culls: once the first phase's sets are
// drawn into the view's depth, the view's depth pyramid is rebuilt from
// that depth (depth_pyramid.h), and each instance the first phase found
// behind last frame's depth is tested again against it
// (instance_reveal.cs.sc), so whatever the frame shows is drawn this
// frame and none of it a frame late. The pyramid then stays for the next
// frame's first phase.

#pragma once

namespace engine::renderer {

struct FrameFlushContext;

/// After the camera's first-phase sets are drawn into the view's depth
/// (the G-buffer's, or the forward path's scene depth): rebuilds the
/// view's depth pyramid from that depth, then records, for each set whose
/// first phase set instances aside, the second phase against the new
/// pyramid (record_instance_reveal), outside any target. Returns whether
/// one was recorded, for the caller to bind its target again and draw the
/// revealed lists; false, recording nothing, while r_instance_occlusion
/// is off or the view draws no sets. A set whose second phase cannot be
/// recorded, or every set while r_instance_occlusion_reveal is off, has
/// its lists' counters cleared, so its set-aside instances are dropped
/// this frame and never carried into the next. Counted in
/// RendererFrameStats::instanceSetReveals. Render thread; allocates no
/// host memory.
bool reveal_instance_sets(FrameFlushContext &ctx) noexcept;

} // namespace engine::renderer

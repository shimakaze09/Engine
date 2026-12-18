// Declares how the forward path draws the GPU instance sets the camera
// culled: after the opaque runs, each set in one indirect draw through the
// forward instance-list program (pbr_instance_list.vs.sc), lit, shadowed
// and image-lit as the physically-based run is.

#pragma once

namespace engine::renderer {

struct ForwardDraws;
struct FrameFlushContext;

/// Draws, into the forward path's bound scene target, each instance set
/// the view's camera culled this frame (instance_set_pass.h), through the
/// first phase's lists or with `revealed` the second phase's
/// (instance_set_reveal.h), with the physically-based program's lights,
/// shadows and image-based light; then binds the run's program again.
/// Does nothing on the deferred path, where the G-buffer draws them, or
/// where the forward list program is unavailable.
void draw_forward_instance_sets(FrameFlushContext &ctx, ForwardDraws &draws,
                                bool revealed) noexcept;

} // namespace engine::renderer

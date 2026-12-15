// Declares the G-buffer pass: its setup, reload and release, which the
// frame pass set runs on the programs it keeps for the pass, and the
// flush that draws the deferred path's opaque, physically based batches
// into the G-buffer's targets.

#pragma once

#include "gbuffer_pass_state.h"
#include "instance_set_pass.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the static program, its INSTANCED sibling where the static one
/// has no instancing toggle and the device instances, and the skinned
/// program where the device uploads mat4 arrays, and resolves them.
/// Soft-fail: without the static program the pass is unavailable (and the
/// view draws forward), which it logs and returns false for; a missing
/// sibling or skinned program is logged and drawn around.
bool init_gbuffer_pass(GBufferPassResources &pass,
                       const RenderDevice *dev) noexcept;

/// Re-reads the programs and their parameters after a shader reload;
/// false, with the pass unavailable, when the static program or one of
/// its required parameters is gone. The shaders are kept, so a later
/// reload that fixes them brings them back.
bool resolve_gbuffer_pass(GBufferPassResources &pass,
                          const RenderDevice *dev) noexcept;

/// Destroys the programs.
void release_gbuffer_pass(GBufferPassResources &pass,
                          const RenderDevice *dev) noexcept;

/// Clears the G-buffer and draws the view's opaque, physically based
/// batches into it: a batch at a time, instanced where it can be, and a
/// skinned command posed through the skinned program. A batch of another
/// shading model is left for the forward-over pass, since the G-buffer
/// carries no channel saying which model lit a pixel. Then the view's
/// instance sets `sets` culled, when it is not null. Render thread;
/// allocates nothing.
void flush_gbuffer_pass(FrameFlushContext &ctx, GBufferPassResources &pass,
                        const InstanceSetResources *sets) noexcept;

} // namespace engine::renderer

// Declares the deferred lighting pass, the deferred path's row: its setup,
// reload and release, which the frame pass set runs on the state it keeps
// for the pass and on each view's tile light texture, and the flush that
// lights the G-buffer into the scene colour.

#pragma once

#include "deferred_lighting_state.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the lighting program, resolves its parameters and allocates the
/// light data the pass packs, then loads the G-buffer debug program.
/// Soft-fail: without the lighting program, a required parameter or the
/// light data the pass is unavailable (and the view draws forward), which
/// it logs and returns false for; without the debug program the debug
/// view is not drawn. Nothing is built on a device that cannot run the
/// deferred path (device_runs_deferred).
bool init_deferred_lighting_pass(DeferredLightingResources &pass,
                                 const RenderDevice *dev) noexcept;

/// Re-reads the programs and their parameters after a shader reload;
/// false, with the pass unavailable, when the lighting program or one of
/// its required parameters is gone. The shaders are kept, so a later
/// reload that fixes them brings them back.
bool resolve_deferred_lighting_pass(DeferredLightingResources &pass,
                                    const RenderDevice *dev) noexcept;

/// Destroys the programs and frees the light data buffer. The device is
/// unused: the pass owns no device object, each view's light table being
/// its targets'.
void release_deferred_lighting_pass(DeferredLightingResources &pass,
                                    const RenderDevice *dev) noexcept;

/// Destroys one view's light table texture.
void release_deferred_lighting_targets(DeferredLightingViewTargets &targets,
                                       const RenderDevice *dev) noexcept;

/// The deferred path, over the G-buffer and the SSAO pass's occlusion
/// (where it ran): CPU tile light culling and the light table upload,
/// then the G-buffer debug view or the deferred lighting into
/// the scene colour. Render thread; allocates only when the view's light
/// table outgrows its texture.
void flush_deferred_path(FrameFlushContext &ctx,
                         DeferredLightingResources &pass,
                         DeferredLightingViewTargets &targets) noexcept;

} // namespace engine::renderer

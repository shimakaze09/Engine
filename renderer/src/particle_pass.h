// Declares the particle pass: its setup, reload and release, which the
// frame pass set runs on the state it keeps for the pass, and the flush
// that draws a view's ParticleDrawList over the scene, after its surfaces
// and before post-processing. Alpha batches draw
// far to near and their particles far to near; additive ones in any order.
// Soft particles fade against the opaque depth the deferred path leaves in
// its G-buffer; a forward frame draws them with hard edges.

#pragma once

#include "particle_pass_state.h"

#include "engine/renderer/particle_draw.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the program and creates the quad, the instance stream and the
/// scratch. Soft-fail: a missing piece leaves the pass unavailable, logs
/// why and returns false. Render thread; allocates once.
bool init_particle_pass(ParticlePassResources &pass,
                        const RenderDevice *dev) noexcept;

/// Re-reads the program and its parameters after a shader reload; false
/// when a required parameter is gone, or when what a reload cannot restore
/// (the geometry and scratch) is missing.
bool resolve_particle_pass(ParticlePassResources &pass,
                           const RenderDevice *dev) noexcept;

/// Destroys the pass's device resources and frees its scratch.
void release_particle_pass(ParticlePassResources &pass,
                           const RenderDevice *dev) noexcept;

/// Draws `list` into the view's scene color target with the view's
/// camera, through `pass`, the state the frame pass set keeps for it.
/// `deferred` says the frame drew the deferred path, whose G-buffer depth soft
/// particles fade against; a forward frame has no copy of its depth it may
/// sample, so its particles have hard edges. Nothing for a null or empty list
/// or an unavailable pass. Render thread; allocates nothing.
void flush_particle_pass(FrameFlushContext &ctx, ParticlePassResources &pass,
                         const ParticleDrawList *list, bool deferred) noexcept;

} // namespace engine::renderer

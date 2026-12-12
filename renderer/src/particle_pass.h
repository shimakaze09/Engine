// Declares the particle pass: its setup, reload and release, and the flush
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
/// scratch. Soft-fail: a missing piece leaves the pass unavailable and
/// logs why. Render thread; allocates once.
void init_particle_pass(ParticlePassResources &pass,
                        const RenderDevice *dev) noexcept;

/// Re-reads the program and its parameters after a shader reload; false
/// when a required parameter is gone.
bool resolve_particle_pass_program(ParticlePassResources &pass,
                                   const RenderDevice *dev) noexcept;

/// Destroys the pass's device resources and frees its scratch.
void release_particle_pass(ParticlePassResources &pass,
                           const RenderDevice *dev) noexcept;

/// Draws `list` into the view's scene color target with the view's
/// camera. `deferred` says the frame drew the deferred path, whose
/// G-buffer depth soft particles fade against; a forward frame has no
/// copy of its depth it may sample, so its particles have hard edges.
/// Nothing for a null or empty list or an unavailable pass. Render
/// thread; allocates nothing.
void flush_particle_pass(FrameFlushContext &ctx, const ParticleDrawList *list,
                         bool deferred) noexcept;

/// Whether the pass's geometry and scratch exist: what a shader reload
/// cannot restore, so a reload re-enables the pass only when they do.
bool particle_pass_resources_ready(const ParticlePassResources &pass) noexcept;

} // namespace engine::renderer

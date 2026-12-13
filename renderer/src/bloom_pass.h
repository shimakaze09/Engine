// Declares the bloom pass: its setup, reload and release, which the frame
// pass set runs on the programs it keeps for the pass, and the flush that
// keeps the bright part of a view's image and blurs it down a mip chain
// and back up for the tonemap to composite. Each view's chain is managed
// by ensure_bloom_targets and release_bloom_targets
// (command_buffer_post_resources.h).

#pragma once

#include "bloom_pass_state.h"

#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the three programs and resolves their parameters. Soft-fail: a
/// missing piece leaves the pass unavailable, logs why and returns false.
bool init_bloom_pass(BloomPassResources &pass,
                     const RenderDevice *dev) noexcept;

/// Re-reads the programs and their parameters after a shader reload;
/// false, with the pass unavailable, when a program or a required
/// parameter is gone.
bool resolve_bloom_pass(BloomPassResources &pass,
                        const RenderDevice *dev) noexcept;

/// Destroys the programs; each view's chain goes with
/// release_bloom_targets.
void release_bloom_pass(BloomPassResources &pass,
                        const RenderDevice *dev) noexcept;

/// Whether the pass will run for `ctx`'s view: it is available and
/// r_bloom is on. Cannot fail.
bool bloom_active(const BloomPassResources &pass,
                  const FrameFlushContext &ctx) noexcept;

/// Draws the bright part of the view's image so far (post_chain_input)
/// down `chain` and back up through `pass`, and returns the chain's top
/// level for the tonemap; invalid when the chain cannot be created at the
/// view's drawable size, which is then not tried again until the size
/// changes. Render thread; allocates device targets only when the size
/// changes.
DeviceTextureHandle flush_bloom_pass(FrameFlushContext &ctx,
                                     const BloomPassResources &pass,
                                     BloomViewTargets &chain) noexcept;

} // namespace engine::renderer

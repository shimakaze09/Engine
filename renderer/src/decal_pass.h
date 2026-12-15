// Declares the decal pass: its setup, reload and release, which the frame
// pass set runs on the state it keeps for the pass, and the flush that
// draws a view's DecalDrawList into the G-buffer's albedo after the opaque
// surfaces and before the deferred lighting, so a decal is lit, shadowed
// and occluded as the surface under it is.

#pragma once

#include "decal_pass_state.h"

#include "engine/renderer/decal_draw.h"
#include "engine/renderer/render_device.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the program and creates the box. Soft-fail: without either the
/// pass is unavailable, which it logs and returns false for, and the
/// frame draws no decals. Render thread.
bool init_decal_pass(DecalPassResources &pass,
                     const RenderDevice *dev) noexcept;

/// Re-reads the program and its parameters after a shader reload; false
/// when a required parameter is gone or the box is missing.
bool resolve_decal_pass(DecalPassResources &pass,
                        const RenderDevice *dev) noexcept;

/// Destroys the program and the box.
void release_decal_pass(DecalPassResources &pass,
                        const RenderDevice *dev) noexcept;

/// Whether `list` holds a decal to draw.
bool decal_list_draws(const DecalDrawList *list) noexcept;

/// Draws `list`, in order, into the view's G-buffer albedo: each decal's
/// box with its back faces, so a camera inside the box still draws it,
/// covering the albedo's colour of every surface inside the box and on
/// its layers by the decal's opacity and leaving the metallic. Nothing
/// for an empty list or an unavailable pass. Render thread; allocates
/// nothing.
void flush_decal_pass(FrameFlushContext &ctx, DecalPassResources &pass,
                      const DecalDrawList &list) noexcept;

} // namespace engine::renderer

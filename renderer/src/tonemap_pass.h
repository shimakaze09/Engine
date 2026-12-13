// Declares the tonemap pass: its setup, reload and release, which the
// frame pass set runs on the program it keeps for the pass, and the flush
// that maps a view's HDR image to its LDR final target.

#pragma once

#include "tonemap_pass_state.h"

#include "engine/renderer/render_device.h"
#include "engine/renderer/view_post.h"

namespace engine::renderer {

struct FrameFlushContext;

/// Loads the program and resolves its parameters. False, logged as an
/// Error, when the program or a required parameter is missing; the row is
/// required (FramePassLifecycle::required), so the backend fails with it.
bool init_tonemap_pass(TonemapPassResources &pass,
                       const RenderDevice *dev) noexcept;

/// Re-reads the program and its parameters after a shader reload; false,
/// with the pass unavailable, when the program or a required parameter is
/// gone. The shader is kept, so a later reload that fixes it brings it
/// back.
bool resolve_tonemap_pass(TonemapPassResources &pass,
                          const RenderDevice *dev) noexcept;

/// Destroys the program.
void release_tonemap_pass(TonemapPassResources &pass,
                          const RenderDevice *dev) noexcept;

/// Maps the view's post input (post_chain_input), with the frame's bloom
/// (ctx.bloom) composited, to its LDR final target through the frame's
/// adapted exposure (ctx.exposure), each where its pass ran and the
/// program reads it, and through the view's exposure, display transform
/// and grade. `viewPost` is the view's finishing settings, or null for
/// the cvars'. The view's image is then its final target, until the FXAA
/// pass draws it back into the scene colour. Render thread; allocates
/// nothing.
void flush_tonemap_pass(FrameFlushContext &ctx,
                        const TonemapPassResources &pass,
                        const ViewPostSettings *viewPost = nullptr) noexcept;

} // namespace engine::renderer

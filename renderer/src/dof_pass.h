// Declares the depth-of-field pass: its setup, reload and release, which
// the frame pass set runs on the state and the per-view targets it keeps
// for the pass, the thin-lens circle of confusion it blurs by, and the
// flush that blurs a view's image after the temporal resolve and ahead of
// motion blur and bloom. Out-of-focus
// regions are gathered as bokeh at half resolution, far ones without
// bleeding over what is in focus in front of them and near ones spreading
// over what is behind, as a lens does (scatter-as-gather, Jimenez 2014).

#pragma once

#include "dof_pass_state.h"

#include "engine/renderer/render_device.h"
#include "engine/renderer/view_post.h"

namespace engine::renderer {

struct FrameFlushContext;

/// The radius of the largest circle the pass draws, as a fraction of the
/// image height: two and a half percent, 18 pixels at 720 lines.
inline constexpr float kMaxBokehRadiusFraction = 0.025F;

/// Loads the three programs and resolves their parameters. Soft-fail: a
/// missing piece leaves the pass unavailable, logs why and returns false.
bool init_dof_pass(DofPassResources &pass, const RenderDevice *dev) noexcept;

/// Re-reads the programs and their parameters after a shader reload;
/// false, with the pass unavailable, when a program or a required
/// parameter is gone.
bool resolve_dof_pass(DofPassResources &pass, const RenderDevice *dev) noexcept;

/// Destroys the programs; each view's targets go with release_dof_targets.
void release_dof_pass(DofPassResources &pass, const RenderDevice *dev) noexcept;

/// Destroys one view's targets.
void release_dof_targets(DofViewTargets &targets,
                         const RenderDevice *dev) noexcept;

/// Whether the pass will blur this view: it is available and `post` turns
/// depth of field on. Cannot fail.
bool dof_active(const DofPassResources &pass,
                const ViewPostSettings *post) noexcept;

/// Blurs `input`, the view's image so far, by the depth of field `post`
/// names, drawing through `pass` into the view's `targets`, and returns
/// the result for the later passes to read; returns `input` itself when
/// the pass is not active for the view, the view's lens is not usable or
/// its targets cannot be created. Render thread; allocates device targets
/// only when the drawable size changes.
DeviceTextureHandle flush_dof_pass(FrameFlushContext &ctx,
                                   const DofPassResources &pass,
                                   DofViewTargets &targets,
                                   const ViewPostSettings *post,
                                   DeviceTextureHandle input) noexcept;

} // namespace engine::renderer

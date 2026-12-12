// Declares the depth-of-field pass: its setup, reload and release, the
// thin-lens circle of confusion it blurs by, and the flush that blurs a
// view's image after the temporal resolve and ahead of bloom. Out-of-focus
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
/// missing piece leaves the pass unavailable and logs why.
void init_dof_pass(DofPassResources &pass, const RenderDevice *dev) noexcept;

/// Re-reads the programs and their parameters after a shader reload;
/// false when a required parameter is gone.
bool resolve_dof_pass_programs(DofPassResources &pass,
                               const RenderDevice *dev) noexcept;

/// Destroys the programs; each view's targets go with release_dof_targets.
void release_dof_pass(DofPassResources &pass) noexcept;

/// Destroys one view's targets.
void release_dof_targets(DofViewTargets &targets,
                         const RenderDevice *dev) noexcept;

/// Blurs `input`, the view's image so far, by the depth of field `post`
/// names and returns the result, for the post chain to read; returns
/// `input` itself when `post` is null, its depth of field is off, the pass
/// is unavailable or its targets cannot be created. Render thread;
/// allocates device targets only when the drawable size changes.
DeviceTextureHandle flush_dof_pass(FrameFlushContext &ctx,
                                   const ViewPostSettings *post,
                                   DeviceTextureHandle input) noexcept;

} // namespace engine::renderer

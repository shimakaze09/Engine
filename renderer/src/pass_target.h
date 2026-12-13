// Declares how a pass binds the render target it draws into. The device
// opens a fresh view on every bind, and a view without a rectangle of its
// own inherits the one its id last carried, so a pass that bound without
// setting one drew wherever an unrelated pass had been drawing. Binding
// through here sets the rectangle with the target, and the pass's state
// with them when it has one, so no pass can inherit another's. Letting go
// of targets goes through here too, once for a run of them.

#pragma once

#include "engine/renderer/render_device.h"

#include <span>

namespace engine::renderer {

/// A rectangle of a render target in pixels, from its top-left corner.
struct TargetRect final {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

/// Binds `target`, the zero handle for the window's back buffer, and the
/// rectangle `rect` the pass draws into. A device without one of these
/// entry points is skipped over it. Render thread.
void bind_pass_target(const RenderDevice *dev, RenderTargetHandle target,
                      TargetRect rect) noexcept;

/// The same, then applies `state`, the pass's depth, blend and cull state.
void bind_pass_target(const RenderDevice *dev, RenderTargetHandle target,
                      TargetRect rect, const RenderState &state) noexcept;

/// Binds the back buffer with no rectangle, to let go of an off-screen
/// target: before it is destroyed, or sampled by a later pass. Nothing
/// may draw until the next bind_pass_target sets one. Render thread.
void unbind_pass_target(const RenderDevice *dev) noexcept;

/// Lets go of the bound target once, then destroys each of `targets`,
/// skipping the zero handle: a run of passes that each drew into a target
/// of its own (a cubemap's faces) gives them up together, since every bind
/// opens a device view and one frame holds a bounded number of them.
/// Render thread.
void release_pass_targets(const RenderDevice *dev,
                          std::span<const RenderTargetHandle> targets) noexcept;

} // namespace engine::renderer

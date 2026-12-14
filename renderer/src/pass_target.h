// Declares how a pass binds the render target it draws into. The device
// opens a fresh view on every bind, and a view without a rectangle of its
// own inherits the one its id last carried, so a pass that bound without
// setting one drew wherever an unrelated pass had been drawing. Binding
// through here sets the rectangle with the target, and the pass's state
// with them when it has one, so no pass can inherit another's. Each bind
// also declares what the pass does with the target's contents, as the
// load and store ops Vulkan, Metal, Direct3D 12 and the SDL3 GPU API
// begin a render pass with, and the clears follow from that declaration
// rather than from a call of the pass's own. Letting go of targets goes
// through here too, once for a run of them.

#pragma once

#include "engine/renderer/render_device.h"

#include <array>
#include <cstdint>
#include <span>

namespace engine::renderer {

/// A rectangle of a render target in pixels, from its top-left corner.
struct TargetRect final {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

/// What a pass does with an attachment's contents as it begins.
enum class LoadOp : std::uint8_t {
  /// Keeps what earlier passes left there.
  Load,
  /// Starts from the declaration's clear value.
  Clear,
  /// Starts from anything: the pass writes every pixel it covers before
  /// anything reads one.
  DontCare,
};

/// What becomes of an attachment's contents as the pass ends.
enum class StoreOp : std::uint8_t {
  /// Kept for a later pass, a later frame or the present to read.
  Store,
  /// Dropped: nothing reads them after the pass.
  DontCare,
};

/// What a pass declares about the target it binds: what it loads and
/// stores of the colour and of the depth, and the colour a Clear starts
/// from. A depth Clear starts from the far plane, and leaves the stencil
/// as it was. An op for an attachment the target does not have is moot.
struct PassAttachments final {
  LoadOp colorLoad = LoadOp::Load;
  StoreOp colorStore = StoreOp::Store;
  LoadOp depthLoad = LoadOp::Load;
  StoreOp depthStore = StoreOp::Store;
  std::array<float, 4> clearColor{0.0F, 0.0F, 0.0F, 0.0F};
};

/// Draws over what the target holds and keeps all of it.
inline constexpr PassAttachments kDrawOver{};

/// Writes every pixel of the colour without reading it, as a fullscreen
/// pass does, and keeps any depth the target has as it was.
inline constexpr PassAttachments kOverwriteColor{.colorLoad = LoadOp::DontCare};

/// Binds `target`, the zero handle for the window's back buffer, and the
/// rectangle `rect` the pass draws into, then clears what `attachments`
/// loads with LoadOp::Clear. A device without one of these entry points
/// is skipped over it. The other ops are declarations: the bgfx device
/// keeps every attachment and needs none of them. Render thread.
void bind_pass_target(const RenderDevice *dev, RenderTargetHandle target,
                      TargetRect rect,
                      const PassAttachments &attachments) noexcept;

/// The same, applying `state`, the pass's depth, blend and cull state,
/// before the clear.
void bind_pass_target(const RenderDevice *dev, RenderTargetHandle target,
                      TargetRect rect, const PassAttachments &attachments,
                      const RenderState &state) noexcept;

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

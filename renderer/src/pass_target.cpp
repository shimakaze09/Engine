// Implements how a pass binds its render target (pass_target.h).

#include "pass_target.h"

#include "engine/core/assertion.h"

namespace engine::renderer {

namespace {

/// Binds `target` and sets `rect` on the view the bind opened.
void bind_target_rect(const RenderDevice *dev, RenderTargetHandle target,
                      TargetRect rect) noexcept {
  if (dev->bind_render_target != nullptr) {
    dev->bind_render_target(target);
  }
  // After the bind: the rectangle applies to the view the bind opened.
  if (dev->set_viewport != nullptr) {
    dev->set_viewport(rect.x, rect.y, rect.width, rect.height);
  }
}

/// Clears what `attachments` loads with LoadOp::Clear, in one call.
void clear_declared(const RenderDevice *dev,
                    const PassAttachments &attachments) noexcept {
  std::uint8_t flags = 0U;
  if (attachments.colorLoad == LoadOp::Clear) {
    flags |= static_cast<std::uint8_t>(ClearFlags::Color);
  }
  if (attachments.depthLoad == LoadOp::Clear) {
    flags |= static_cast<std::uint8_t>(ClearFlags::Depth);
  }
  if ((flags == 0U) || (dev->clear == nullptr)) {
    return;
  }
  const std::array<float, 4> &color = attachments.clearColor;
  dev->clear(static_cast<ClearFlags>(flags), color[0], color[1], color[2],
             color[3]);
}

} // namespace

bool declares_target_formats(const RenderDevice *dev, RenderTargetHandle target,
                             const PassAttachments &attachments) noexcept {
  TargetFormats made{};
  if ((dev == nullptr) || (dev->target_formats == nullptr) ||
      !dev->target_formats(target, &made)) {
    return true;
  }
  return (attachments.formats != nullptr) && (*attachments.formats == made);
}

void bind_pass_target(const RenderDevice *dev, RenderTargetHandle target,
                      TargetRect rect,
                      const PassAttachments &attachments) noexcept {
  if (dev == nullptr) {
    return;
  }
  ENGINE_ASSERT(declares_target_formats(dev, target, attachments));
  bind_target_rect(dev, target, rect);
  clear_declared(dev, attachments);
}

void bind_pass_target(const RenderDevice *dev, RenderTargetHandle target,
                      TargetRect rect, const PassAttachments &attachments,
                      const RenderState &state) noexcept {
  if (dev == nullptr) {
    return;
  }
  ENGINE_ASSERT(declares_target_formats(dev, target, attachments));
  bind_target_rect(dev, target, rect);
  if (dev->apply_render_state != nullptr) {
    dev->apply_render_state(state);
  }
  clear_declared(dev, attachments);
}

void unbind_pass_target(const RenderDevice *dev) noexcept {
  if ((dev != nullptr) && (dev->bind_render_target != nullptr)) {
    dev->bind_render_target(kBackBufferTarget);
  }
}

void release_pass_targets(
    const RenderDevice *dev,
    std::span<const RenderTargetHandle> targets) noexcept {
  unbind_pass_target(dev);
  if ((dev == nullptr) || (dev->destroy_render_target == nullptr)) {
    return;
  }
  for (const RenderTargetHandle target : targets) {
    if (target.value != 0U) {
      dev->destroy_render_target(target);
    }
  }
}

} // namespace engine::renderer

// Implements how a pass binds its render target (pass_target.h).

#include "pass_target.h"

namespace engine::renderer {

void bind_pass_target(const RenderDevice *dev, RenderTargetHandle target,
                      TargetRect rect) noexcept {
  if (dev == nullptr) {
    return;
  }
  if (dev->bind_render_target != nullptr) {
    dev->bind_render_target(target);
  }
  // After the bind: the rectangle applies to the view the bind opened.
  if (dev->set_viewport != nullptr) {
    dev->set_viewport(rect.x, rect.y, rect.width, rect.height);
  }
}

void bind_pass_target(const RenderDevice *dev, RenderTargetHandle target,
                      TargetRect rect, const RenderState &state) noexcept {
  bind_pass_target(dev, target, rect);
  if ((dev != nullptr) && (dev->apply_render_state != nullptr)) {
    dev->apply_render_state(state);
  }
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

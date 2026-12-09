// Reports the bgfx swapchain's state to the renderer through the device
// table: the back buffer's size and whether the frame applies a reset.

#include "render_device_bgfx_swapchain.h"

#include "render_device_bgfx_context.h"

namespace engine::renderer::bgfx_backend {

void bgfx_back_buffer_size(std::int32_t *width, std::int32_t *height) noexcept {
  const BgfxDeviceContext &ctx = device_context();
  if (width != nullptr) {
    *width = ctx.backBufferWidth;
  }
  if (height != nullptr) {
    *height = ctx.backBufferHeight;
  }
}

bool bgfx_frame_applies_reset() noexcept {
  return device_context().frameAppliesReset;
}

} // namespace engine::renderer::bgfx_backend

// The device-independent parts of the render device contract: the answers
// a caller gets when the active device does not provide a hook.

#include "engine/renderer/render_device.h"

#include "engine/core/platform.h"

namespace engine::renderer {

void device_back_buffer_size(const RenderDevice *dev, std::int32_t *width,
                             std::int32_t *height) noexcept {
  int w = 0;
  int h = 0;
  if ((dev != nullptr) && (dev->back_buffer_size != nullptr)) {
    std::int32_t reportedWidth = 0;
    std::int32_t reportedHeight = 0;
    dev->back_buffer_size(&reportedWidth, &reportedHeight);
    w = reportedWidth;
    h = reportedHeight;
  } else {
    core::render_drawable_size(&w, &h);
  }
  if (width != nullptr) {
    *width = (w > 0) ? w : 1;
  }
  if (height != nullptr) {
    *height = (h > 0) ? h : 1;
  }
}

} // namespace engine::renderer

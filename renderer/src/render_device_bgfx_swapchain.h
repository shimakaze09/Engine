// The bgfx device's answers about the swapchain the frame being recorded
// presents to: its size, and whether a reset applies to the frame. Both
// change only where the device resets the swapchain, between one frame's
// submit and the next frame's first bind (render_device_bgfx_frame).

#pragma once

#include <cstdint>

namespace engine::renderer::bgfx_backend {

/// RenderDevice::back_buffer_size for the bgfx device: the size the
/// swapchain was last created or reset at, in pixels.
void bgfx_back_buffer_size(std::int32_t *width, std::int32_t *height) noexcept;

/// RenderDevice::frame_applies_reset for the bgfx device.
bool bgfx_frame_applies_reset() noexcept;

} // namespace engine::renderer::bgfx_backend

// The bgfx device's swapchain as the frame being recorded sees it: the
// start of each frame brings it to the window's size and to r_vsync, and
// the renderer asks its size and whether this frame applies a reset. The
// end of each frame records how many passes it opened.

#pragma once

#include <cstdint>

namespace engine::renderer::bgfx_backend {

/// RenderDevice::begin_frame for the bgfx device: resets the swapchain when
/// the window's drawable size or r_vsync changed since the last reset, and
/// drops any capture held across a resize. Render thread, before the
/// frame's first bind.
void bgfx_begin_frame() noexcept;

/// RenderDevice::back_buffer_size for the bgfx device: the size the
/// swapchain was last created or reset at, in pixels.
void bgfx_back_buffer_size(std::int32_t *width, std::int32_t *height) noexcept;

/// RenderDevice::frame_applies_reset for the bgfx device.
bool bgfx_frame_applies_reset() noexcept;

/// Records in the device's stats the passes the frame just submitted
/// opened, and the most any frame has, before its views are reset.
void record_frame_passes() noexcept;

} // namespace engine::renderer::bgfx_backend

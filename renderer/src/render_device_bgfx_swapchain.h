// The bgfx device's swapchain as the frame being recorded sees it: the
// start of each frame brings it to the window's size and to r_vsync, and
// the renderer asks its size and whether this frame applies a reset. The
// end of each frame records what it did: the passes it opened and the
// calls its draws made, which the device's debug stats report.

#pragma once

#include "engine/renderer/render_device.h"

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

/// RenderDevice::frame_passes_free for the bgfx device: the passes this
/// frame may open before claim_sequential_view refuses one.
std::uint32_t bgfx_frame_passes_free() noexcept;

/// Records in the device's stats what the frame just submitted did: the
/// passes it opened and the most any frame has, and its binds, parameter
/// uploads and draws, which start again from zero; and the driver's last
/// count of GPU memory. Before its views are reset.
void record_frame_stats() noexcept;

/// RenderDevice::debug_stats for the bgfx device: the counts the last
/// finished frame recorded, and the device's running totals.
DeviceDebugStats bgfx_debug_stats() noexcept;

} // namespace engine::renderer::bgfx_backend

// Counts what the bgfx render device's buffers hold on the CPU, for the
// suite that checks nothing leaks.

#pragma once

#include <cstddef>

namespace engine::renderer {

/// CPU staging copies held by vertex buffers not yet realized on the GPU:
/// zero once every such buffer has been realized, destroyed, or swept by
/// shutdown_render_device.
std::size_t render_device_bgfx_live_staging_blocks() noexcept;

} // namespace engine::renderer

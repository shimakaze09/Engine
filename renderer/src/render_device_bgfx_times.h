// The bgfx device's pass labels and GPU times: the label each view is opened
// under, which a graphics debugger's capture shows as the view's name, and
// bgfx's own timers for its views and frames, read after each frame and
// matched to those labels (gpu_pass_timeline.h).

#pragma once

#include "engine/renderer/render_device.h"

#include <cstdint>

namespace engine::renderer::bgfx_backend {

/// Times device entries: fills `device`'s label_passes, time_passes and
/// gpu_times.
void fill_bgfx_times_entries(RenderDevice *device) noexcept;

/// Records that `view` of the frame being recorded opens under the label in
/// force, and gives it that name when it had another.
void label_view(std::uint16_t view) noexcept;

/// Ends the frame bgfx just submitted as number `submitted`, before its
/// views are reset: takes the times bgfx has for the frames before it, and
/// puts the frame's own label back in force.
void record_gpu_times(std::uint32_t submitted) noexcept;

/// Forgets every label and time, for a device that shuts down.
void reset_gpu_times() noexcept;

} // namespace engine::renderer::bgfx_backend

// The live render device's clip-depth range and render-target origin,
// which projections and render-target sampling follow. Answers the GL
// conventions while no device exists.
#pragma once

namespace engine::renderer {

/// Live device clip-depth convention (false = GL [-1,1]); projection
/// builders and frustum extraction key off this, defaulting to GL when
/// no device is initialized.
bool device_depth_zero_one() noexcept;

/// Live device render-target texture origin (true = bottom-left, the
/// GL family); consumers sampling engine render targets outside the
/// pass list flip V accordingly.
bool device_target_origin_bottom_left() noexcept;

} // namespace engine::renderer

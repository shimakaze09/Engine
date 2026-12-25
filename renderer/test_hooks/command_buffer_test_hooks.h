// What each render view last drew, for the suites that check which views a
// frame rendered and through which camera.

#pragma once

#include <cstdint>

#include "engine/renderer/camera.h"
#include "engine/renderer/render_view.h"

namespace engine::renderer {

/// The camera a view last rendered its scene with; a default camera before
/// it first did.
CameraState render_view_camera(RenderViewId view) noexcept;

/// How many frames a view has rendered its scene in this renderer
/// lifetime; a hidden view's count stands still.
std::uint64_t render_view_frame_count(RenderViewId view) noexcept;

/// Whether the last image a view rendered follows on from the one before,
/// as motion blur asks; false before it first did.
bool render_view_follows_last_image(RenderViewId view) noexcept;

} // namespace engine::renderer

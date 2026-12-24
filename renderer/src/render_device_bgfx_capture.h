// Hands the bgfx device's back-buffer captures to bgfx so that each reads
// back the frame it was made for, on every backend. Direct3D 12 reads one
// frame behind, so its captures are held for a frame, and a capture held
// across a resize is dropped instead of reading a recreated, blank buffer.

#pragma once

namespace engine::renderer::bgfx_backend {

/// Hands bgfx a capture of the frame being finished, to be written to
/// `path`. On a backend whose capture reads one frame behind, it is held
/// and submitted with the next frame. A capture that cannot be held (no
/// slot left, or a path past the slot's length) is dropped with an Error.
/// Render thread only.
void submit_capture(const char *path) noexcept;

/// Submits the captures held from the previous frame with this one. Call
/// it before this frame's own captures are made.
void submit_held_captures() noexcept;

#if defined(ENGINE_TEST_HOOKS)
/// Submits the capture of this frame a suite asked for
/// (render_device_bgfx_request_screenshot); false when none did.
bool submit_test_capture() noexcept;
#else
constexpr bool submit_test_capture() noexcept { return false; }
#endif

/// Drops every held capture with an Error naming its path. Call this when
/// issuing a swapchain reset that changes the back buffer's size: the
/// reset recreates the buffers a held capture would read. A dropped
/// capture writes no file. Render thread only.
void drop_held_captures_for_resize() noexcept;

} // namespace engine::renderer::bgfx_backend

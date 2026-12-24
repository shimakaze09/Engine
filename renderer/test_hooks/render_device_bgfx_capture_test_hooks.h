// Has the bgfx render device write out a frame, for the suites that check
// what it drew.

#pragma once

namespace engine::renderer {

/// Asks for the presented back buffer to be written to `path` as a TGA by
/// the next present_render_device, through bgfx's readback. The file
/// appears a frame or two later, once bgfx hands the pixels back, so a
/// caller presents further frames and then looks for it. The path is
/// copied; one that does not fit, or a null one, is refused and nothing is
/// requested. A TGA is read without an image codec and costs no encoding,
/// unlike request_screenshot's PNG.
bool render_device_bgfx_request_screenshot(const char *path) noexcept;

} // namespace engine::renderer

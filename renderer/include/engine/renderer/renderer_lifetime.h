// Whether the renderer is open, and the render device work inside its
// lifetime uses. Below the command buffer, so mesh uploads and the frame
// alike ask it for the device.

#pragma once

namespace engine::renderer {

struct RenderDevice;

/// The render device for work inside the renderer's lifetime that needs
/// one: created on demand while the renderer is open (the null device on
/// a headless run, which never creates one up front), and null once
/// shutdown_renderer has run, instead of a device brought back behind the
/// renderer's back. Mesh uploads go through here rather than calling
/// initialize_render_device themselves.
const RenderDevice *acquire_render_device() noexcept;

} // namespace engine::renderer

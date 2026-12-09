// The renderer-lifetime seam for suites that compile mesh_loader.cpp on its
// own, without renderer_lifetime.cpp and the latch it owns: the
// device the fake render device publishes, created on demand as the real
// acquire_render_device does while the renderer is open.

#include "engine/renderer/renderer_lifetime.h"
#include "fake_render_device.h"

namespace engine::renderer {

const RenderDevice *acquire_render_device() noexcept {
  return initialize_render_device() ? render_device() : nullptr;
}

} // namespace engine::renderer

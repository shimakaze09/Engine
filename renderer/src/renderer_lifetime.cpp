// Owns the renderer lifetime latch and hands out the render device only
// while the renderer is open, so a device is never brought back behind a
// shutdown.

#include "engine/renderer/renderer_lifetime.h"

#include "engine/core/logging.h"
#include "engine/renderer/render_device.h"
#include "renderer_lifetime_latch.h"

namespace engine::renderer {

namespace {

/// The backend initializes lazily from the first flush and shutdown ends
/// with `backend = BackendState{}`, which clears both the initialized and
/// failed flags; without this latch those two states are identical, and
/// a flush issued after teardown re-runs full initialization against a
/// destroyed device and shader system.
bool g_shutDown = false;

/// True once a refusal has been logged in the current closed lifetime.
bool g_shutDownRefusalLogged = false;

} // namespace

void open_renderer_lifetime() noexcept {
  g_shutDown = false;
  g_shutDownRefusalLogged = false;
}

void close_renderer_lifetime() noexcept {
  g_shutDown = true;
  g_shutDownRefusalLogged = false;
}

bool renderer_work_refused(const char *reason) noexcept {
  if (!g_shutDown) {
    return false;
  }
  if (!g_shutDownRefusalLogged) {
    g_shutDownRefusalLogged = true;
    core::log_message(core::LogLevel::Warning, "renderer", reason);
  }
  return true;
}

const RenderDevice *acquire_render_device() noexcept {
  if (renderer_work_refused("renderer work issued after shutdown_renderer; "
                            "ignored rather than re-initializing the device")) {
    return nullptr;
  }
  return initialize_render_device() ? render_device() : nullptr;
}

} // namespace engine::renderer

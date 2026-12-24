// Holds and submits the bgfx device's back-buffer captures (see
// render_device_bgfx_capture.h). A held capture is dropped on a resize
// because Direct3D 12's ResizeBuffers releases the buffer it would read:
// letting it through wrote a blank frame of the new size.

#include "render_device_bgfx_capture.h"

#include "engine/core/logging.h"
#include "render_device_bgfx_internal.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iterator>

#if defined(ENGINE_TEST_HOOKS)
#include "render_device_bgfx_capture_test_hooks.h"
#endif

namespace engine::renderer::bgfx_backend {

namespace {

/// The largest capture path any source hands submit_capture: the
/// ENGINE_BGFX_SCREENSHOT diagnostic's buffer, which is the widest.
constexpr std::size_t kMaxCapturePath = 1024U;

/// Captures held for the next frame, at most one per source (a test's
/// readback, the public request, the diagnostic), so three slots.
struct HeldCapture final {
  char path[kMaxCapturePath] = {};
};
HeldCapture g_heldCaptures[3] = {};
std::size_t g_heldCaptureCount = 0U;

/// Whether bgfx's capture on this backend reads the frame before the one
/// it is submitted with. bgfx's Direct3D 12 backend takes the back buffer
/// one behind the frame being rendered (requestScreenShot reads
/// m_backBufferColor[idx - 1] while the submit renders into idx), so a
/// capture submitted with frame F holds frame F - 1. Every other backend
/// reads the frame the capture rides with.
bool capture_reads_previous_frame() noexcept {
  return bgfx::getRendererType() == bgfx::RendererType::Direct3D12;
}

} // namespace

void submit_capture(const char *path) noexcept {
  if (!capture_reads_previous_frame()) {
    bgfx::requestScreenShot(BGFX_INVALID_HANDLE, path);
    return;
  }
  const std::size_t length = std::strlen(path);
  if ((g_heldCaptureCount >= std::size(g_heldCaptures)) ||
      (length >= kMaxCapturePath)) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "screenshot dropped: no room to hold it for the frame "
                      "it reads back");
    return;
  }
  std::memcpy(g_heldCaptures[g_heldCaptureCount].path, path, length + 1U);
  ++g_heldCaptureCount;
}

void submit_held_captures() noexcept {
  for (std::size_t i = 0U; i < g_heldCaptureCount; ++i) {
    bgfx::requestScreenShot(BGFX_INVALID_HANDLE, g_heldCaptures[i].path);
  }
  g_heldCaptureCount = 0U;
}

void drop_held_captures_for_resize() noexcept {
  for (std::size_t i = 0U; i < g_heldCaptureCount; ++i) {
    // The precision bounds the path to its slot, so the message always
    // fits; GCC cannot see that a held path is shorter than its slot.
    char message[kMaxCapturePath + 96U] = {};
    std::snprintf(message, sizeof(message),
                  "screenshot dropped: the window was resized before %.*s "
                  "could be read back",
                  static_cast<int>(kMaxCapturePath - 1U),
                  g_heldCaptures[i].path);
    core::log_message(core::LogLevel::Error, "renderer", message);
  }
  g_heldCaptureCount = 0U;
}

} // namespace engine::renderer::bgfx_backend

#if defined(ENGINE_TEST_HOOKS)
namespace engine::renderer {

namespace {

/// The one pending request; empty when none is.
char g_testCapturePath[512] = {};

} // namespace

bool render_device_bgfx_request_screenshot(const char *path) noexcept {
  if (path == nullptr) {
    return false;
  }
  const std::size_t length = std::strlen(path);
  if ((length == 0U) || (length >= sizeof(g_testCapturePath))) {
    return false;
  }
  std::memcpy(g_testCapturePath, path, length + 1U);
  return true;
}

bool bgfx_backend::submit_test_capture() noexcept {
  if (g_testCapturePath[0] == '\0') {
    return false;
  }
  submit_capture(g_testCapturePath);
  g_testCapturePath[0] = '\0';
  return true;
}

} // namespace engine::renderer
#endif

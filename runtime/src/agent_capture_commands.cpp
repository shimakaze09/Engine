// Implements the console commands an agent captures the presented frame
// with (decision 0027): capture asks the renderer for the next presented
// frame as a PNG, and holds the agent's next call until the frame has been
// read back and written, so capture_report then says whether it landed.
// A run without a rendering device -- a headless player -- refuses the
// capture with that reason.

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/renderer/screenshot.h"

#include <cstdio>
#include <cstring>

namespace engine::runtime {

namespace {

/// Frames a capture may wait for its read-back before the hold lets the
/// agent go on: bgfx returns the pixels a frame or two after the request,
/// three where Direct3D 12 holds a capture a frame, so this only bounds a
/// device that never answers. capture_report then says it did not land.
constexpr std::uint32_t kMaxCaptureFrames = 120U;

/// The capture waiting for its frame, if any.
struct PendingCapture final {
  bool waiting = false;
  /// last_screenshot_result().sequence when it was requested.
  std::uint32_t sequenceBefore = 0U;
  /// Hold checks (one a frame) since it was requested.
  std::uint32_t framesWaited = 0U;
};

PendingCapture g_pending{};

constexpr core::ConsoleArg kCaptureArgs[] = {
    {"path", core::ConsoleValueType::String, true,
     "Where to write the PNG: a relative path ending in .png", false, 0.0,
     0.0},
};
constexpr core::ConsoleCommandSpec kCaptureSpec{
    "capture",
    "Save the next presented frame as a PNG; the next call waits for it",
    kCaptureArgs,
    1U,
    core::ConsoleValueType::Boolean,
    "True once the capture is requested; capture_report says if it landed",
    false};
constexpr core::ConsoleCommandSpec kReportSpec{
    "capture_report",
    "Say whether the last capture was written, and where",
    nullptr,
    0U,
    core::ConsoleValueType::Boolean,
    "True when the last finished capture was written",
    false};

bool ends_with_png(const char *path) noexcept {
  const std::size_t length = std::strlen(path);
  return (length > 4U) && (std::strcmp(path + length - 4U, ".png") == 0);
}

void cmd_capture(const char *const *args, int, void *) noexcept {
  if (!agent_path_stays_inside(args[1]) || !ends_with_png(args[1])) {
    core::console_fail("capture refused: the path must be relative, with no "
                       "'..', and end in .png");
    return;
  }
  if (g_pending.waiting) {
    core::console_fail("capture refused: a capture is still waiting");
    return;
  }
  const std::uint32_t before = renderer::last_screenshot_result().sequence;
  if (!renderer::request_screenshot(args[1], nullptr)) {
    core::console_fail("capture refused: no rendering device to read back "
                       "from, or the path does not fit; the log says which");
    return;
  }
  g_pending = PendingCapture{true, before, 0U};
  core::console_return_boolean(true);
}

void cmd_report(const char *const *, int, void *) noexcept {
  const renderer::ScreenshotResult result = renderer::last_screenshot_result();
  char text[600] = {};
  if (result.sequence == 0U) {
    std::snprintf(text, sizeof(text), "no capture has finished");
  } else {
    std::snprintf(text, sizeof(text), "%s %s",
                  result.succeeded ? "wrote" : "could not write", result.path);
  }
  core::console_print(text);
  core::console_return_boolean((result.sequence != 0U) && result.succeeded);
}

} // namespace

bool agent_capture_pending() noexcept {
  if (!g_pending.waiting) {
    return false;
  }
  if ((renderer::last_screenshot_result().sequence != g_pending.sequenceBefore) ||
      (++g_pending.framesWaited > kMaxCaptureFrames)) {
    g_pending.waiting = false;
  }
  return g_pending.waiting;
}

void register_agent_capture_commands() noexcept {
  g_pending = PendingCapture{};
  static_cast<void>(
      core::console_register(kCaptureSpec, &cmd_capture, nullptr));
  static_cast<void>(core::console_register(kReportSpec, &cmd_report, nullptr));
}

} // namespace engine::runtime

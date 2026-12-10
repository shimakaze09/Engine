// GPU regression for issue #1311: on the frame where the window changed
// size, the editor's UI was drawn at the window's new size into the back
// buffer's old size, cropping it or putting it in a corner. The editor's
// ImGui backend sizes its view from ImGui's display size, which SDL's
// backend reads from the window after the frame's event pump, while the
// device reset its swapchain only between frames. The device now resets
// when a frame begins, before the editor draws (#1297's fix), so both
// read the same size.
//
// The editor's own overlay path draws the UI: the pipeline calls the
// bridge's new_frame and render where the editor's run, and they run the
// editor's SDL and bgfx ImGui backends. The UI is two landmarks, a magenta
// square in its top-left corner and a green one in its bottom-right. Every
// frame read, from before a resize through the frames after it, must show
// both in the back buffer's own corners. A UI drawn at another size than
// the back buffer moves the green square off the corner, or off the
// buffer. The window shrinks once and then grows, and each resize must
// reach the back buffer within the frames read.
//
// As in window_resize_present_gpu_test.cpp, one frame per resize may yield
// no capture, because no backend can read that frame back; a capture that
// does arrive is always checked.

#include "../gpu_scene_fixture.h"

#include "engine/core/platform.h"

#include "imgui_impl_bgfx.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <cstdint>
#include <cstdio>

namespace {

using engine::runtime::World;
using engine::tests::CapturedFrame;

/// Frames read after each resize request. X11 applies a resize when its
/// configure event arrives, a frame or two after the request; six covers
/// that with room to spare, and every frame read is checked.
constexpr int kFramesPerResize = 6;
/// Frames a capture may take to arrive before that frame counts as one
/// that could not be read back (window_resize_present_gpu_test.cpp).
constexpr int kCaptureDeliveryFrames = 3;
/// Frames per resize that may yield no capture.
constexpr int kUnreadableFramesPerResize = 1;

/// Side of each landmark, in ImGui's logical points.
constexpr float kMarkSide = 24.0F;
/// Side of the block read in each corner of the back buffer, in pixels:
/// inside the landmark at any framebuffer scale of 1 or more.
constexpr std::uint32_t kReadSide = 8U;
/// A landmark channel reads 255 where it is lit and 0 where it is not,
/// through a back buffer with no tonemap; these leave room for any
/// rounding and nothing else.
constexpr double kLit = 200.0;
constexpr double kDark = 55.0;

/// Draws the landmarks at the corners of ImGui's display, through the
/// editor's renderer, as editor_render does.
void draw_landmarks() noexcept {
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  ImDrawList *drawList = ImGui::GetForegroundDrawList();
  drawList->AddRectFilled(ImVec2(0.0F, 0.0F), ImVec2(kMarkSide, kMarkSide),
                          IM_COL32(255, 0, 255, 255));
  drawList->AddRectFilled(ImVec2(size.x - kMarkSide, size.y - kMarkSide),
                          size, IM_COL32(0, 255, 0, 255));
  ImGui::Render();
  ImGui_ImplBgfx_RenderDrawData(ImGui::GetDrawData());
}

/// Begins an ImGui frame as editor_new_frame does.
void begin_ui_frame() noexcept {
  ImGui_ImplBgfx_NewFrame();
  ImGui_ImplSDL3_NewFrame();
  ImGui::NewFrame();
}

/// The mean of `channel` (0 blue, 1 green, 2 red) over the kReadSide block
/// in a corner of the frame: top-left when `bottomRight` is false.
double corner(const CapturedFrame &frame, bool bottomRight,
              std::uint32_t channel) noexcept {
  const std::uint32_t x0 = bottomRight ? frame.width - kReadSide : 0U;
  const std::uint32_t y0 = bottomRight ? frame.height - kReadSide : 0U;
  return engine::tests::mean_channel(frame, channel, x0, y0, x0 + kReadSide,
                                     y0 + kReadSide);
}

/// Captures the next frame and checks both landmarks sit in its corners.
/// Returns 1 for a frame that holds them, 0 for one that does not, and -1
/// when no capture arrived.
int capture_and_check(engine::EnginePipeline &pipeline, const char *what,
                      std::uint32_t *outWidth) noexcept {
  char path[96] = {};
  std::snprintf(path, sizeof(path), "editor_ui_resize_%s.tga", what);
  CapturedFrame frame{};
  if (!engine::tests::capture_presented_frame(pipeline, path, &frame,
                                              kCaptureDeliveryFrames) ||
      (frame.width < 64U) || (frame.height < 64U)) {
    return -1;
  }
  *outWidth = frame.width;
  const double tlRed = corner(frame, false, 2U);
  const double tlGreen = corner(frame, false, 1U);
  const double brRed = corner(frame, true, 2U);
  const double brGreen = corner(frame, true, 1U);
  const bool held = (tlRed > kLit) && (tlGreen < kDark) &&
                    (brGreen > kLit) && (brRed < kDark);
  if (!held) {
    std::fprintf(stderr,
                 "FAIL: %s (%ux%u): top-left red %.1f green %.1f, "
                 "bottom-right red %.1f green %.1f\n",
                 what, frame.width, frame.height, tlRed, tlGreen, brRed,
                 brGreen);
  }
  return held ? 1 : 0;
}

/// Requests `width` x `height` and checks every frame after it; false when
/// a frame misplaced the UI or the back buffer never changed size.
bool resize_and_check(engine::EnginePipeline &pipeline, int width, int height,
                      std::uint32_t *backBufferWidth) noexcept {
  engine::core::WindowGeometry geometry{};
  geometry.width = width;
  geometry.height = height;
  if (!engine::core::platform_apply_window_geometry(geometry)) {
    std::fprintf(stderr, "FAIL: the window refused %dx%d\n", width, height);
    return false;
  }
  bool allHeld = true;
  bool resized = false;
  int unreadable = 0;
  for (int frame = 0; frame < kFramesPerResize; ++frame) {
    char what[48] = {};
    std::snprintf(what, sizeof(what), "%dx%d_frame%d", width, height, frame);
    std::uint32_t frameWidth = 0U;
    const int held = capture_and_check(pipeline, what, &frameWidth);
    if (held < 0) {
      if (++unreadable > kUnreadableFramesPerResize) {
        std::fprintf(stderr, "FAIL: %s: no capture, %d frames unreadable\n",
                     what, unreadable);
        return false;
      }
      std::printf("%s: no capture (the resize's unreadable frame)\n", what);
      continue;
    }
    allHeld = (held == 1) && allHeld;
    resized = resized || (frameWidth != *backBufferWidth);
  }
  if (!resized) {
    std::fprintf(stderr,
                 "FAIL: the back buffer stayed %u wide after asking for "
                 "%dx%d\n",
                 *backBufferWidth, width, height);
    return false;
  }
  std::uint32_t settled = 0U;
  if (capture_and_check(pipeline, "settled", &settled) != 1) {
    return false;
  }
  *backBufferWidth = settled;
  return allHeld;
}

/// The window the platform layer opened: the test's only one.
SDL_Window *platform_window() noexcept {
  int count = 0;
  SDL_Window **windows = SDL_GetWindows(&count);
  SDL_Window *window = ((windows != nullptr) && (count > 0)) ? windows[0]
                                                             : nullptr;
  SDL_free(windows);
  return window;
}

int run_with_ui(engine::EnginePipeline &pipeline) noexcept {
  // Past the window's first reveal, which on a small screen resizes it.
  if (!engine::tests::settle_frames(pipeline, 8)) {
    return 11;
  }
  std::uint32_t backBufferWidth = 0U;
  const int before = capture_and_check(pipeline, "before", &backBufferWidth);
  if (before < 0) {
    std::printf("SKIPPED: no readback\n");
    return 0;
  }
  if (before == 0) {
    return 12; // the landmarks do not hold even without a resize
  }
  // Both sizes fit the smallest CI screen (macOS, 1024x768), so the window
  // manager grants them as asked; the second is larger than the first.
  if (!resize_and_check(pipeline, 800, 500, &backBufferWidth)) {
    return 13;
  }
  if (!resize_and_check(pipeline, 960, 600, &backBufferWidth)) {
    return 14;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &) noexcept {
  SDL_Window *window = platform_window();
  if (window == nullptr) {
    std::fprintf(stderr, "FAIL: the platform opened no window\n");
    return 10;
  }
  ImGui::CreateContext();
  if (!ImGui_ImplSDL3_InitForOther(window)) {
    ImGui::DestroyContext();
    std::fprintf(stderr, "FAIL: the SDL ImGui backend did not start\n");
    return 10;
  }
  if (!ImGui_ImplBgfx_Init()) {
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    std::fprintf(stderr, "FAIL: the bgfx ImGui backend did not start\n");
    return 10;
  }
  engine::tests::detail::g_overlayNewFrame = &begin_ui_frame;
  engine::tests::detail::g_overlayRender = &draw_landmarks;
  const int result = run_with_ui(pipeline);
  engine::tests::detail::g_overlayNewFrame = nullptr;
  engine::tests::detail::g_overlayRender = nullptr;
  ImGui_ImplBgfx_Shutdown();
  ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
  return result;
}

} // namespace

/// Runs the suite.
int main() {
  return engine::tests::run_gpu_scene_test("editor_ui_resize_gpu_test",
                                           &run);
}

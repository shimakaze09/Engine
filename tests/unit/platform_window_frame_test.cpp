// Verifies the app-drawn window frame's hit classification
// (classify_window_hit) and its refusals without a window. A restored
// window resizes from each edge and corner within the border; a maximized
// one has no border; the caption moves the window except over its
// controls; a point outside the caption is the client's; and asking for
// the frame, or sending a window command, before there is a window or on
// the headless window leaves everything as it was.

#include "../test_harness.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/platform_window_frame.h"

namespace {

using engine::core::classify_window_hit;
using engine::core::WindowFrameLayout;
using engine::core::WindowHit;

engine::tests::TestContext g_tests;

constexpr float kWidth = 800.0F;
constexpr float kHeight = 600.0F;
constexpr float kBorder = 6.0F;

/// A 40-unit title bar across the top with a menu from 40 to 200 and the
/// window's buttons in the last 138 units.
WindowFrameLayout bar() noexcept {
  WindowFrameLayout layout{};
  layout.caption = {0.0F, 0.0F, kWidth, 40.0F};
  layout.controls[0] = {40.0F, 0.0F, 160.0F, 40.0F};
  layout.controls[1] = {kWidth - 138.0F, 0.0F, 138.0F, 40.0F};
  layout.controlCount = 2U;
  return layout;
}

engine::core::WindowHitArea area(bool maximized) noexcept {
  return engine::core::WindowHitArea{kWidth, kHeight, kBorder, maximized};
}

WindowHit hit(float x, float y, bool maximized = false) noexcept {
  return classify_window_hit(x, y, area(maximized), bar());
}

void check_resize_border() noexcept {
  g_tests.check((hit(0.0F, 0.0F) == WindowHit::ResizeTopLeft) &&
                    (hit(kWidth - 1.0F, 0.0F) == WindowHit::ResizeTopRight) &&
                    (hit(0.0F, kHeight - 1.0F) == WindowHit::ResizeBottomLeft) &&
                    (hit(kWidth - 1.0F, kHeight - 1.0F) ==
                     WindowHit::ResizeBottomRight),
                "each corner resizes diagonally");
  g_tests.check((hit(400.0F, 2.0F) == WindowHit::ResizeTop) &&
                    (hit(400.0F, kHeight - 2.0F) == WindowHit::ResizeBottom) &&
                    (hit(2.0F, 300.0F) == WindowHit::ResizeLeft) &&
                    (hit(kWidth - 2.0F, 300.0F) == WindowHit::ResizeRight),
                "each edge resizes along its axis");
  g_tests.check((hit(400.0F, kBorder - 0.01F) == WindowHit::ResizeTop) &&
                    (hit(400.0F, kBorder) == WindowHit::Caption),
                "the border ends exactly at its width");
  g_tests.check((hit(0.0F, 0.0F, true) != WindowHit::ResizeTopLeft) &&
                    (hit(400.0F, 2.0F, true) == WindowHit::Caption) &&
                    (hit(2.0F, 300.0F, true) == WindowHit::Client),
                "a maximized window keeps no resize border");
}

void check_caption() noexcept {
  g_tests.check(hit(20.0F, 20.0F) == WindowHit::Caption,
                "the bar's empty stretch moves the window");
  g_tests.check(hit(300.0F, 20.0F) == WindowHit::Caption,
                "the stretch between controls moves the window");
  g_tests.check((hit(100.0F, 20.0F) == WindowHit::Client) &&
                    (hit(kWidth - 20.0F, 20.0F) == WindowHit::Client),
                "a control takes the mouse");
  g_tests.check(hit(400.0F, 300.0F) == WindowHit::Client,
                "below the bar is the client's");
  WindowFrameLayout none{};
  g_tests.check(classify_window_hit(400.0F, 20.0F, area(false), none) ==
                    WindowHit::Client,
                "with no caption published nothing moves the window");
  WindowFrameLayout overfull = bar();
  overfull.controlCount = 1000U;
  g_tests.check(classify_window_hit(300.0F, 20.0F, area(false), overfull) ==
                    WindowHit::Caption,
                "a count past the capacity reads only the stored controls");
}

void check_no_window() noexcept {
  using namespace engine::core;
  g_tests.check(!platform_set_custom_frame(true) && !platform_custom_frame(),
                "before initialization there is no frame to take");
  g_tests.check(!platform_window_command(WindowCommand::Close),
                "before initialization there is no window to close");
  PlatformConfig config{};
  config.headless = true;
  if (!initialize_platform(config)) {
    g_tests.check(false, "the headless platform starts");
    return;
  }
  g_tests.check(!platform_set_custom_frame(true) && !platform_custom_frame(),
                "the headless window keeps its frame");
  shutdown_platform();
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  check_resize_border();
  check_caption();
  check_no_window();
  engine::core::shutdown_logging();
  return g_tests.finish("platform_window_frame");
}

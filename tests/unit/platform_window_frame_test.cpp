// Verifies the app-drawn window frame's pure parts and its refusals
// without a window. A restored window resizes from each edge and corner
// within the border; a maximized one has no border; the caption moves the
// window except over its controls, and its maximize button is named as
// one; a point outside the caption is the client's. A maximized window
// fills its monitor's work area, two pixels short of an edge where a
// taskbar auto-hides (#1382). Two caption presses close in time and place
// are a double-click. Asking for the frame, or sending a window command,
// before there is a window or on the headless window leaves everything as
// it was.

#include "../test_harness.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/platform_window_frame.h"

#include <cstdint>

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

/// The maximize button is its own hit, over the caption and the control
/// it is also listed as, where the restored window's top border does not
/// take the point first.
void check_maximize_button() noexcept {
  WindowFrameLayout layout = bar();
  layout.maximizeButton = {kWidth - 92.0F, 0.0F, 46.0F, 40.0F};
  const auto at = [&layout](float x, float y, bool maximized) {
    return classify_window_hit(x, y, area(maximized), layout);
  };
  g_tests.check((at(kWidth - 70.0F, 20.0F, false) ==
                 WindowHit::MaximizeButton) &&
                    (at(kWidth - 70.0F, 1.0F, true) ==
                     WindowHit::MaximizeButton),
                "the maximize button is named, maximized or not");
  g_tests.check((at(kWidth - 70.0F, 1.0F, false) == WindowHit::ResizeTop) &&
                    (at(kWidth - 120.0F, 20.0F, false) == WindowHit::Client) &&
                    (at(300.0F, 20.0F, false) == WindowHit::Caption),
                "the top border, the other buttons and the caption stay theirs");
}

/// A 1920 by 1080 monitor at the origin and one to its right.
constexpr engine::core::ScreenRect kMonitor{0, 0, 1920, 1080};
constexpr engine::core::ScreenRect kSecondMonitor{1920, 0, 4480, 1440};

bool same(const engine::core::ScreenRect &a,
          const engine::core::ScreenRect &b) noexcept {
  return (a.left == b.left) && (a.top == b.top) && (a.right == b.right) &&
         (a.bottom == b.bottom);
}

void check_maximized_bounds() noexcept {
  using engine::core::HiddenBarEdges;
  using engine::core::maximized_window_bounds;
  using engine::core::ScreenRect;
  const ScreenRect bottomBar{0, 0, 1920, 1040};
  g_tests.check(same(maximized_window_bounds(bottomBar, kMonitor, {}),
                     bottomBar),
                "a maximized window leaves a shown taskbar its place");
  const ScreenRect secondWork{1920, 0, 4480, 1392};
  g_tests.check(same(maximized_window_bounds(secondWork, kSecondMonitor, {}),
                     secondWork),
                "on another monitor it fills that monitor's work area");
  HiddenBarEdges bottom{};
  bottom.bottom = true;
  g_tests.check(same(maximized_window_bounds(kMonitor, kMonitor, bottom),
                     ScreenRect{0, 0, 1920, 1078}),
                "an auto-hidden taskbar keeps two pixels to rise from");
  HiddenBarEdges leftAndTop{};
  leftAndTop.left = true;
  leftAndTop.top = true;
  g_tests.check(same(maximized_window_bounds(kSecondMonitor, kSecondMonitor,
                                             leftAndTop),
                     ScreenRect{1922, 2, 4480, 1440}),
                "on each edge it waits on");
  g_tests.check(same(maximized_window_bounds(bottomBar, kMonitor, bottom),
                     bottomBar),
                "an edge the work area already stops short of is left as is");
}

void check_double_click() noexcept {
  using engine::core::caption_double_click;
  using engine::core::CaptionPress;
  using engine::core::kCaptionDoubleClickNs;
  using engine::core::kCaptionDoubleClickSlop;
  const CaptionPress first{1000000000U, 300.0F, 20.0F, true};
  const auto second = [&first](std::uint64_t afterNs, float dx, float dy) {
    return caption_double_click(
        first,
        CaptionPress{first.timeNs + afterNs, first.x + dx, first.y + dy, true},
        kCaptionDoubleClickNs, kCaptionDoubleClickSlop);
  };
  g_tests.check(second(200000000U, 2.0F, -2.0F) &&
                    second(kCaptionDoubleClickNs, kCaptionDoubleClickSlop,
                           -kCaptionDoubleClickSlop),
                "a second press soon after and close by is a double-click");
  g_tests.check(!second(kCaptionDoubleClickNs + 1U, 0.0F, 0.0F) &&
                    !second(100000000U, kCaptionDoubleClickSlop + 1.0F, 0.0F) &&
                    !second(100000000U, 0.0F, -kCaptionDoubleClickSlop - 1.0F),
                "one too late or too far is not");
  const CaptionPress earlier{first.timeNs - 1U, first.x, first.y, true};
  g_tests.check(!caption_double_click(CaptionPress{}, first,
                                      kCaptionDoubleClickNs,
                                      kCaptionDoubleClickSlop) &&
                    !caption_double_click(first, earlier, kCaptionDoubleClickNs,
                                          kCaptionDoubleClickSlop),
                "nor is a first press, or one stamped before the last");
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
  const CaptionButtonState button = platform_window_maximize_button();
  g_tests.check(!button.hovered && !button.pressed,
                "with the system frame the OS tracks no maximize button");
  shutdown_platform();
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  check_resize_border();
  check_caption();
  check_maximize_button();
  check_maximized_bounds();
  check_double_click();
  check_no_window();
  engine::core::shutdown_logging();
  return g_tests.finish("platform_window_frame");
}

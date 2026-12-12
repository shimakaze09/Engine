// Declares the application window's own frame: a window whose title bar
// and border the app draws, as Visual Studio Code's and Unity 6's editors
// do, while the OS still drags, resizes, snaps and maximizes it through
// the regions the app publishes each frame; and the commands the app's
// own minimize, maximize and close buttons send.

#pragma once

#include <cstddef>
#include <cstdint>

namespace engine::core {

/// A rectangle in window units, from the top-left of the window's client
/// area: the units platform_window_geometry and the UI use.
struct WindowRect final {
  float x = 0.0F;
  float y = 0.0F;
  float width = 0.0F;
  float height = 0.0F;
};

/// The most controls one title bar names.
inline constexpr std::size_t kMaxCaptionControls = 8U;

/// What the app's title bar is made of, for the window's hit tests.
struct WindowFrameLayout final {
  /// The title bar: a press on it outside every control moves the window,
  /// and the OS's own caption handling applies (on Windows a double click
  /// maximizes or restores and a drag to an edge snaps).
  WindowRect caption{};
  /// The title bar's menus and buttons, which take the mouse as the rest
  /// of the window does.
  WindowRect controls[kMaxCaptionControls]{};
  std::uint32_t controlCount = 0U;
  /// The maximize button, also listed among the controls. Windows 11 shows
  /// its snap layouts while the pointer rests on a window's maximize
  /// button, so the OS is told where it is; zero size for none.
  WindowRect maximizeButton{};
};

/// What a point of a window drawing its own frame is for.
enum class WindowHit : std::uint8_t {
  Client,
  Caption,
  ResizeTopLeft,
  ResizeTop,
  ResizeTopRight,
  ResizeRight,
  ResizeBottomRight,
  ResizeBottom,
  ResizeBottomLeft,
  ResizeLeft,
  /// The maximize button the layout names, as the OS's own maximize button
  /// is to it.
  MaximizeButton,
};

/// The window a point is classified in: its size in window units, how far
/// in from a restored window's edge a press resizes it, and whether it is
/// maximized.
struct WindowHitArea final {
  float width = 0.0F;
  float height = 0.0F;
  float border = 0.0F;
  bool maximized = false;
};

/// Classifies the point (`x`, `y`) of `area`: within the border of a
/// restored window's edge, that edge's resize (a corner's within the
/// border of both), since the OS border that resized it is gone; on
/// `layout`'s maximize button, that button; in its caption outside every
/// control, the caption; anywhere else, the client. A maximized window
/// keeps no resize border. Pure; any thread.
WindowHit classify_window_hit(float x, float y, const WindowHitArea &area,
                              const WindowFrameLayout &layout) noexcept;

/// A rectangle in screen pixels, its edges named as a Windows RECT's are:
/// `right` and `bottom` lie one past the last pixel.
struct ScreenRect final {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;
};

/// The edges of a monitor where an auto-hidden taskbar or panel waits.
struct HiddenBarEdges final {
  bool left = false;
  bool top = false;
  bool right = false;
  bool bottom = false;
};

/// The rectangle a maximized window with the app-drawn frame fills on a
/// monitor: its work area, the monitor less a shown taskbar, as a native
/// frame's maximized window fills it; and where a taskbar auto-hides on an
/// edge the work area reaches, two pixels short of that edge, so the
/// pointer arriving there still raises the taskbar. A window filling the
/// whole monitor would be taken for a full-screen app and drawn over the
/// taskbar. Pure; any thread.
ScreenRect maximized_window_bounds(const ScreenRect &work,
                                   const ScreenRect &monitor,
                                   const HiddenBarEdges &hidden) noexcept;

/// A press the window manager took as the start of a title-bar drag: when,
/// in nanoseconds on one clock, and where, in window units.
struct CaptionPress final {
  std::uint64_t timeNs = 0U;
  float x = 0.0F;
  float y = 0.0F;
  bool valid = false;
};

/// The longest gap between a double-click's two presses on the title bar,
/// in nanoseconds: GTK's default double-click time.
inline constexpr std::uint64_t kCaptionDoubleClickNs = 400000000U;

/// How far apart a double-click's two presses may land, in window units.
inline constexpr float kCaptionDoubleClickSlop = 4.0F;

/// True when `press` is the second click of a double-click begun by
/// `previous`: both valid, `press` no later than `intervalNs` after it and
/// within `slop` of it on each axis. Pure; any thread.
bool caption_double_click(const CaptionPress &previous,
                          const CaptionPress &press, std::uint64_t intervalNs,
                          float slop) noexcept;

/// True draws the window's frame in the app: the OS title bar and border
/// go, and the window's hit tests read the layout last published with
/// platform_set_window_frame_layout. False gives the frame back to the OS.
/// Returns false, leaving the frame as it was and logging why, when there
/// is no window to change (headless, before initialization) or the
/// platform will not hand a window's frame over. Main thread.
bool platform_set_custom_frame(bool enabled) noexcept;

/// Whether the app draws the window's frame now. Main thread.
bool platform_custom_frame() noexcept;

/// Publishes the title bar the window's hit tests read, kept until the
/// next call; at most kMaxCaptionControls controls are kept. Main thread,
/// once a frame while the app draws the frame: the OS asks on the main
/// thread too, as it pumps the window's events.
void platform_set_window_frame_layout(const WindowFrameLayout &layout) noexcept;

/// What the app's caption buttons ask of the window.
enum class WindowCommand : std::uint8_t {
  Minimize,
  /// Maximizes a restored window and restores a maximized one.
  ToggleMaximize,
  /// Posts the quit request the OS's close button posts, so an app's
  /// unsaved-changes prompt runs as it does for that button.
  Close,
};

/// Carries out `command` on the window; false, logged, when there is no
/// window or the OS refused. Main thread.
bool platform_window_command(WindowCommand command) noexcept;

/// Whether the window is maximized (or fullscreen); false with no window.
/// Main thread.
bool platform_window_maximized() noexcept;

/// The app's maximize button as the OS reports it.
struct CaptionButtonState final {
  bool hovered = false;
  bool pressed = false;
};

/// The maximize button's state while the OS tracks the pointer over it,
/// which Windows does so it can show its snap layouts there, and the app
/// then sees no mouse over the button; both false elsewhere, where the app
/// sees the button's hover and press itself. Main thread.
CaptionButtonState platform_window_maximize_button() noexcept;

} // namespace engine::core

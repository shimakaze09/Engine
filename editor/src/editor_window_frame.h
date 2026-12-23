// The editor window's own frame, in Facet. While the editor.custom_frame
// preference is on, the OS title bar and border are off and the editor's
// top bar is the title bar: its empty stretches move the window, Facet's
// minimize, maximize and close buttons end it on the right, and the OS
// still resizes, snaps and maximizes the window through the title bar's
// layout, published to the platform layer each frame. Off, or where the
// platform will not hand the frame over, the OS frame stays and the top
// bar is only the menu bar.

#pragma once

#include "engine/core/platform_window_frame.h"

#include "imgui.h"

namespace engine::editor {

/// A rectangle of the main viewport, in screen coordinates.
struct WindowRoom final {
  ImVec2 pos{0.0F, 0.0F};
  ImVec2 size{0.0F, 0.0F};
};

/// Registers editor.custom_frame and the layout file's line that keeps
/// it. Once, with ImGui's context current, before the layout file is read.
void register_window_frame() noexcept;

/// Gives the window the frame editor.custom_frame asks for, when that
/// differs from the one it has; a refusal is logged once and the OS frame
/// kept until the preference changes. The top bar and the hub's title bar
/// call it as they start; main thread.
void sync_window_frame() noexcept;

/// Whether the editor draws the window's frame this frame.
bool window_frame_custom() noexcept;

/// The width draw_window_controls takes; 0 while the OS draws the frame.
float window_controls_width() noexcept;

/// Starts this frame's title bar layout in the current window, the bar:
/// its rectangle is the caption.
void begin_caption() noexcept;

/// Marks the last item drawn as one of the caption's controls, which the
/// mouse uses rather than moves the window by.
void caption_control_item() noexcept;

/// Marks the screen rectangle from (`minX`, `minY`) to (`maxX`, `maxY`) as
/// one of the caption's controls.
void caption_control(float minX, float minY, float maxX, float maxY) noexcept;

/// Draws minimize, maximize or restore, and close against the right edge
/// of the current window, the bar, each its full height, then publishes
/// the caption begun with begin_caption to the platform. While the OS
/// draws the frame it draws and publishes nothing; the caption is still
/// kept for caption_layout. Main thread.
void end_caption_with_controls() noexcept;

/// The caption the bar drew last, in the window's client coordinates,
/// whoever draws the frame. Main thread.
const core::WindowFrameLayout &caption_layout() noexcept;

/// The title bar over the project hub, after applying the frame
/// preference: the window's buttons alone, since the hub's sidebar names
/// the engine. Nothing while the OS draws the frame; the hub then starts
/// at the top of the window. Main thread, before the hub.
void draw_hub_title_bar() noexcept;

/// Gives ImGui's next frame a size while the window is minimized, which the
/// SDL backend reports as none: the size the last frame had, or, for a
/// window that started minimized, the one it will open with. Panels laid
/// out in no room would stay slivers once the window is back. Once a frame,
/// after the backends' NewFrame and before ImGui's; main thread.
void keep_size_while_minimized() noexcept;

/// What the bars begun so far this frame leave of the main viewport.
/// ImGui's own work area is the frame before's, so a window laid out in it
/// starts under a bar that has only just appeared. Main thread, inside a
/// frame.
WindowRoom room_under_bars() noexcept;

/// The Preferences row choosing Facet's frame or the system's.
void draw_window_frame_preference() noexcept;

} // namespace engine::editor

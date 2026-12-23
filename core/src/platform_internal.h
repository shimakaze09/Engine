// Private declarations shared by the platform layer's translation units:
// platform.cpp (SDL lifecycle, window, events), platform_cursor.cpp (mouse
// capture and cursor modes), platform_synthetic_input.cpp (simulated keys,
// text and pointer steps), platform_file_dialogs.cpp (native and scripted
// dialogs), platform_window_frame.cpp (the app-drawn frame),
// platform_window_icon.cpp (the icon a window carries itself),
// platform_splash.cpp (the splash the window is while a project loads),
// platform_desktop.cpp (the user's folders and the file manager), the per-OS
// platform_frame_*.cpp files (what a native frame does that SDL's
// borderless window leaves out) and the per-OS platform_os_*.cpp files
// (services that do not touch SDL). Only state and helpers that more than
// one of them needs live here; everything else stays file-local. The header
// names no SDL, bgfx, Lua or ImGui types, so the OS files include it without
// reaching SDL.

#pragma once

#include <cstddef>

struct SDL_Window;
union SDL_Event;

namespace engine::core::platform_detail {

/// Longest path, in bytes with the terminator, the platform path helpers
/// build.
inline constexpr std::size_t kPlatformPathMax = 1024U;

/// The one application window, or null before initialization and after
/// shutdown. Main thread only; platform.cpp creates and destroys it, and
/// the file dialogs parent themselves to it.
inline SDL_Window *g_window = nullptr;

/// True while the platform runs on the offscreen video driver, where there
/// is no cursor to show, hide or hold, so cursor requests are only
/// recorded. Set and cleared by platform.cpp's initialize and shutdown.
inline bool g_headless = false;

/// Logs `message` at error level, appending SDL's last error text when it
/// has one. Defined in platform.cpp, the layer's SDL owner.
void log_sdl_error(const char *message) noexcept;

/// Gives up every hold on the mouse: a camera-drag capture ends where the
/// cursor is, and a game's cursor mode returns to Visible. Called when the
/// window loses focus. Defined in platform_cursor.cpp.
void let_cursor_go() noexcept;

/// let_cursor_go, then forgets which refusals were logged, so the next run
/// logs its own first one. Called as the platform shuts down.
void reset_cursor_state() noexcept;

/// Takes the next event of the simulated input into `outEvent`: the text
/// waiting to be typed, then one pointer step's motion and its press,
/// release or wheel. False once a step is done, and with none waiting, so a
/// caller draining the event queue gets one step a drain. An event of typed
/// text points at the platform's own copy, which stays until the next text
/// is queued. Main thread; defined in platform_synthetic_input.cpp.
bool next_synthetic_event(SDL_Event *outEvent) noexcept;

/// Forgets the simulated input that waits, with the window it was meant
/// for. Called as the platform shuts down.
void reset_synthetic_input() noexcept;

/// Gives the window just created the engine's icon where a window carries
/// its own (Linux); nothing where the executable does. Defined in
/// platform_window_icon.cpp.
void give_window_icon() noexcept;

/// Shows the splash once a frame has been presented to it; nothing when it
/// is on screen already, or headless. Called for each frame presented while
/// the window is a splash. Defined in platform_splash.cpp.
void show_drawn_splash() noexcept;

/// Forgets the app-drawn frame and its title bar layout with the window
/// they belonged to. Called as the platform shuts down. Defined in
/// platform_window_frame.cpp.
void reset_window_frame_state() noexcept;

/// The title-bar side of one polled event while the app draws the frame:
/// a right-click on the caption opens the window menu, as a native title
/// bar's does, and on X11, where the window manager's drag takes both
/// presses, a double-click on it maximizes or restores the window. Defined
/// in platform_window_frame.cpp.
void window_frame_event(const SDL_Event &event) noexcept;

/// Whether the hit test the OS asked last landed on the app's maximize
/// button. Main thread; defined in platform_window_frame.cpp.
bool hit_maximize_button() noexcept;

/// Gives the OS window `nativeWindow` (an HWND on Windows) what a native
/// frame does that SDL's borderless window leaves out: on Windows, a
/// maximized size that leaves the taskbar shown, the shadow, rounded
/// corners and the maximize button's snap layouts. True where there is
/// nothing to add; false, logged, when the OS refused. Main thread;
/// defined per OS in platform_frame_*.cpp.
bool attach_native_frame(void *nativeWindow) noexcept;

/// Takes back what attach_native_frame gave `nativeWindow`; harmless when
/// it gave nothing. Main thread.
void detach_native_frame(void *nativeWindow) noexcept;

/// The maximize button as attach_native_frame's hook tracks it, written to
/// `hovered` and `pressed`; both false where the OS does not track it.
/// Main thread.
void native_maximize_button(bool *hovered, bool *pressed) noexcept;

/// Empties `outBuffer` and returns whether it can hold a result at all.
bool validate_path_output(char *outBuffer, std::size_t bufferCapacity) noexcept;

/// Copies `path` into `outBuffer` with separators and any trailing slash
/// normalized. False, with the buffer emptied, for an empty path or a
/// buffer too small to hold it.
bool copy_normalized_path(const char *path, char *outBuffer,
                          std::size_t bufferCapacity) noexcept;

/// Appends `segment` to the normalized path in `base`, adding a separator
/// when one is missing. False, leaving `base` unextended, when it does not
/// fit in `capacity`.
bool append_path_segment(char *base, std::size_t capacity,
                         const char *segment) noexcept;

/// Writes the file URL of the absolute path `path`, every byte a URL's path
/// does not carry as it is escaped. False, with `out` emptied, for a path
/// that does not start at the root or a URL that does not fit. Defined in
/// platform_desktop.cpp.
bool file_url(const char *path, char *out, std::size_t capacity) noexcept;

/// Builds the per-user data root the save directory lives under. Defined by
/// the OS file CMake selects for the target.
bool build_save_base(char *outBuffer, std::size_t bufferCapacity) noexcept;

} // namespace engine::core::platform_detail

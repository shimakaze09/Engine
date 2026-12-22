// The splash the editor opens a project behind, as Unity's and Unreal's
// editors do: a small window naming the project, the stage the load has
// reached and a bar of how far it has come, drawn as one whole frame
// between bootstrap's stages and over the editor's first frames, then
// replaced by the main window at its stored size. The editor begins each
// splash frame (editor.cpp, which owns the platform backend).

#pragma once

#include <cstdint>

#include "engine/runtime/loading_progress.h"

namespace engine::editor {

/// The splash's size, in points at the display's own scale.
inline constexpr int kSplashWidth = 600;
inline constexpr int kSplashHeight = 340;

/// Opens the window the run starts in: for a project, the splash
/// (core::platform_begin_splash), the main window's stored geometry
/// waiting for it to end; for the hub, the main window at its stored
/// geometry at once. Called once while the editor initializes, after the
/// layout has loaded. Main thread.
void open_editor_window() noexcept;

/// Whether the window is the splash, so a loading stage is drawn on it.
/// Main thread.
bool loading_screen_shown() noexcept;

/// Draws the splash naming `stage`, in an ImGui frame the caller began,
/// then ends the frame and presents it. Each following editor frame owes
/// the splash again until kLoadingOverlayFrames have drawn it
/// (draw_loading_overlay). The splash's frames never count toward revealing
/// the main window. Events stay queued for the first frame. Main thread,
/// render context current; never fails.
void present_loading_frame(runtime::LoadingStage stage) noexcept;

/// Draws the splash over the editor's frame while the frames that follow a
/// presented stage still owe it (the first kLoadingOverlayFrames), its bar
/// moving on to full, so the editor's first frames, the slowest, are drawn
/// behind it. Inside an ImGui frame, after the panels; nothing once those
/// frames are spent. Main thread.
void draw_loading_overlay() noexcept;

/// Ends the splash once its owed frames are drawn: the window is hidden,
/// given back its own size, or the stored geometry when there is one, and
/// revealed by the frames that follow (core::platform_end_splash). Called
/// as an editor frame begins, before the frame is rendered, so it renders
/// at the main window's size.
/// Nothing while frames are still owed or no splash is shown. Main thread.
void end_splash_when_loaded() noexcept;

/// The editor frames the splash stays over: the first builds every
/// pipeline the editor draws with, and ImGui draws a window only from its
/// second frame.
inline constexpr std::uint8_t kLoadingOverlayFrames = 2U;

} // namespace engine::editor

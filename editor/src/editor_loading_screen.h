// The loading screen the editor shows while a project opens: the
// project's name, the stage the load has reached and a bar of how far it
// has come, drawn as one whole frame between bootstrap's stages. The
// editor begins that frame (editor.cpp, which owns the platform backend).

#pragma once

#include "engine/runtime/loading_progress.h"

namespace engine::editor {

/// Whether opening this run shows the loading screen: once the editor has
/// initialized, and only for a project (the hub opens on its own). Main
/// thread.
bool loading_screen_shown() noexcept;

/// Draws the loading screen naming `stage` over the whole window, in an
/// ImGui frame the caller began, then ends the frame and presents it. Each
/// following editor frame owes the screen again until
/// kLoadingOverlayFrames have drawn it (draw_loading_overlay). The frame
/// counts toward revealing the window
/// (core::platform_note_frame_presented), so the screen, not an empty
/// window, is what appears first. Events stay queued for the first frame.
/// Main thread, render context current; never fails.
void present_loading_frame(runtime::LoadingStage stage) noexcept;

/// Draws the loading screen over the editor's frame while the frames that
/// follow a presented loading screen still owe it (the first
/// kLoadingOverlayFrames), its bar moving on to full, so the window goes
/// from the screen straight to the drawn editor. Inside an ImGui frame,
/// after the panels; nothing once those frames are spent. Main thread.
void draw_loading_overlay() noexcept;

/// The editor frames the loading screen stays over: ImGui draws a window
/// from its second frame, so the first shows none of the panels.
inline constexpr std::uint8_t kLoadingOverlayFrames = 2U;

} // namespace engine::editor

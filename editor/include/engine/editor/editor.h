// Declares editor types and APIs for the Engine editor tool.

#pragma once

namespace engine::runtime {
class World;
}

namespace engine::core {
struct PlatformEvent;
} // namespace engine::core

namespace engine::editor {

/// Initializes the owning system for editor.
bool initialize_editor(void *sdlWindow) noexcept;
/// Shuts down the owning system for editor.
void shutdown_editor() noexcept;
/// Queues the marks of the Scene view this frame draws, which shows the World
/// `interpolationAlpha` of the way through the last fixed step, and starts an
/// ImGui frame (call before the frame's views and any panel draw).
void editor_new_frame(float interpolationAlpha) noexcept;
/// Draws all editor panels and renders the ImGui frame.
void editor_render(float frameMs, float utilizationPct) noexcept;
/// Feeds one platform event to ImGui (and gizmo) input.
void editor_process_event(const core::PlatformEvent &event) noexcept;
/// Attaches or detaches the runtime world the editor edits.
void editor_set_world(runtime::World *world) noexcept;
/// True while play mode is active.
bool editor_is_playing() noexcept;
/// True while play mode is paused.
bool editor_is_paused() noexcept;

} // namespace engine::editor

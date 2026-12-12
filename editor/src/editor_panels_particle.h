// Declares the Particle System Editor panel: every field of the open
// .particles asset, its colour and size curves, and a live preview of the
// asset simulated as it is edited.

#pragma once

namespace engine::editor {

/// Draws the dockable Particle System Editor while an asset is open in it
/// (open_particle_editor), stepping its preview by the frame's time; a
/// no-op while none is. Main thread, inside the editor's frame.
void draw_particle_editor_panel() noexcept;

} // namespace engine::editor

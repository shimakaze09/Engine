// Opening the project's startup scene at the start of an editor session,
// once autosave has nothing to offer for recovery.

#pragma once

namespace engine::editor {

/// Opens the armed startup scene into the bound world as the document, as
/// Unity and Godot open a project on its scene, and disarms it: once per
/// session, only while no document is open and nothing is unsaved, and
/// not while autosave holds a recovery to offer. A
/// scene that does not open leaves the built-in world, with a Warning
/// naming it. Does nothing until a world is bound.
void scene_document_open_startup_scene() noexcept;

} // namespace engine::editor

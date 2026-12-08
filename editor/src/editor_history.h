// Undo and redo as the editor's menus and shortcuts see them: one entry
// point that addresses the material document's history or the scene's,
// whichever the author is working in.

#pragma once

namespace engine::editor {

/// Undo/redo address one document at a time: the material editor's own
/// history while its panel is the undo target (open and the last regular
/// window focused), otherwise the scene history. Scene undo/redo run only
/// while the world accepts edits (never during play, after a failed
/// restore, or outside the Input phase); the material record is not the
/// world, so its history follows the panel's own gating.
bool editor_history_can_undo() noexcept;
bool editor_history_can_redo() noexcept;
/// Undoes the last command of the addressed document.
void editor_history_undo() noexcept;
/// Redoes the last undone command of the addressed document.
void editor_history_redo() noexcept;

} // namespace engine::editor

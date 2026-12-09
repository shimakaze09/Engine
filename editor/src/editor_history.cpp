// Routes undo and redo to the material document's history or the
// scene's, and records any open edit gesture before the history moves.

#include "editor_history.h"

#include "editor_commands.h"
#include "editor_material_edit.h"
#include "editor_multi_edit.h"
#include "editor_session.h"

namespace engine::editor {

namespace {

/// True while undo/redo address the material document: its panel is open
/// and was the last regular window focused.
bool material_owns_history() noexcept {
  const MaterialEditorState &state = material_editor_state();
  return state.open && state.undoTarget;
}

} // namespace

bool editor_history_can_undo() noexcept {
  if (material_owns_history()) {
    return material_editor_history().can_undo();
  }
  return world_is_editable() && editor_session().commandHistory.can_undo();
}

bool editor_history_can_redo() noexcept {
  if (material_owns_history()) {
    return material_editor_history().can_redo();
  }
  return world_is_editable() && editor_session().commandHistory.can_redo();
}

// An open gesture (inspector drag, gizmo drag) is recorded before the
// history moves, so its command can never land on top of an intervening
// undo with a snapshot from before it.
void editor_history_undo() noexcept {
  if (material_owns_history()) {
    material_editor_history().undo();
    return;
  }
  if (world_is_editable()) {
    inspector_commit_pending_edit();
    multi_edit_commit_gesture();
    gizmo_commit_gesture();
    editor_session().commandHistory.undo();
  }
}

void editor_history_redo() noexcept {
  if (material_owns_history()) {
    material_editor_history().redo();
    return;
  }
  if (world_is_editable()) {
    inspector_commit_pending_edit();
    multi_edit_commit_gesture();
    gizmo_commit_gesture();
    editor_session().commandHistory.redo();
  }
}

} // namespace engine::editor

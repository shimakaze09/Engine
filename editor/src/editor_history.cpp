// Routes undo and redo to the history of the asset document that is the
// undo target, or the scene's, and records any open edit gesture before
// the history moves.

#include "editor_history.h"

#include "editor_asset_documents.h"
#include "editor_commands.h"
#include "editor_multi_edit.h"
#include "editor_session.h"

namespace engine::editor {

namespace {

/// The history undo and redo address while an asset document's panel is
/// open and was the last regular window focused; null for the scene's.
CommandHistory *asset_history() noexcept {
  return asset_document_undo_target().history;
}

} // namespace

bool editor_history_can_undo() noexcept {
  if (CommandHistory *history = asset_history(); history != nullptr) {
    return history->can_undo();
  }
  return world_is_editable() && editor_session().commandHistory.can_undo();
}

bool editor_history_can_redo() noexcept {
  if (CommandHistory *history = asset_history(); history != nullptr) {
    return history->can_redo();
  }
  return world_is_editable() && editor_session().commandHistory.can_redo();
}

// An open gesture (inspector drag, gizmo drag) is recorded before the
// history moves, so its command can never land on top of an intervening
// undo with a snapshot from before it.
void editor_history_undo() noexcept {
  if (CommandHistory *history = asset_history(); history != nullptr) {
    history->undo();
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
  if (CommandHistory *history = asset_history(); history != nullptr) {
    history->redo();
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

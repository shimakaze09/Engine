// Declares what every asset editor's document shares: the asset it edits,
// its own undo history position, the gesture being recorded, the
// unsaved-change gate in front of closing it or switching it to another
// asset, and the check a save makes first, so a file changed outside the
// editor is not silently written over. Each asset editor keeps its buffer
// beside an AssetDocument and hands the gate its own steps as
// AssetDocumentOps. No ImGui dependency, so the logic is testable headless.

#pragma once

#include <cstdint>

#include "engine/core/file_read.h"
#include "engine/editor/command_history.h"

namespace engine::editor {

/// What an asset editor does once its unsaved-change prompt resolves in
/// favor of going on: close, or open another asset.
enum class PendingDocumentAction : std::uint8_t { None, Close, OpenPath };

/// One asset editor's document state. Its editor owns it, with the buffer
/// it edits and a CommandHistory of its own: an asset's edits never enter
/// the scene's history, so each document's dirty position is its own.
struct AssetDocument {
  bool open = false;
  /// The asset loaded; false shows its editor's load failure instead.
  bool found = false;
  char virtualPath[260] = {};

  /// The history position the file on disk matches; the document is dirty
  /// while the history cursor sits elsewhere (undo past a save re-dirties,
  /// redo back to it re-cleans) or a gesture is live.
  std::uint64_t savedHistoryToken = 0U;
  /// Sticky: a completed gesture changed the asset but no command could be
  /// recorded for it (allocation failure), so the history cursor alone can
  /// no longer prove the asset matches its file. Keeps the document dirty
  /// until a save or reload; undo cannot reach such an edit.
  bool unrecordedEdit = false;
  /// An edit gesture (a drag, say) is under way and not yet recorded.
  bool gestureActive = false;

  /// True while the editor's panel is the undo target: it was the last
  /// regular window focused, so Edit > Undo reaches this document.
  bool undoTarget = false;

  bool unsavedPromptOpen = false;
  PendingDocumentAction pendingAction = PendingDocumentAction::None;
  char pendingOpenPath[260] = {};
  /// Why the last save, or the last reload, did nothing; empty after one
  /// that went through.
  char lastSaveError[320] = {};

  /// What the file held when it was opened, reloaded or last saved.
  core::FileFingerprint diskFingerprint{};
  /// A save found the file changed on disk since; Overwrite or reload.
  bool diskConflict = false;
};

/// An asset editor's own steps, which the gate calls. `context` is handed
/// back to each.
struct AssetDocumentOps final {
  void *context = nullptr;
  /// The log channel the gate reports on.
  const char *logChannel = "editor";
  /// Records the gesture in flight, if any, as one undo step.
  void (*finalize_gesture)(void *context) noexcept = nullptr;
  /// Loads `virtualPath` as a fresh document; the previous one is clean
  /// or discarded by the time this runs.
  void (*open)(void *context, const char *virtualPath) noexcept = nullptr;
  /// Closes without asking; asset_document_close does the bookkeeping.
  void (*close)(void *context) noexcept = nullptr;
  /// Writes the buffer to its file; false, with lastSaveError set, when
  /// it could not.
  bool (*write)(void *context) noexcept = nullptr;
  /// Re-reads the file over the buffer, as one undoable edit, and marks
  /// the document saved; false, changing nothing, when it cannot be read.
  bool (*reload)(void *context) noexcept = nullptr;
};

/// One asset editor's document as the editor-wide gates see it: undo and
/// redo reach its history while it is the undo target, and quitting or
/// switching projects asks first while it is dirty.
struct AssetDocumentRef final {
  /// What it holds, as its window and the prompts name it: "Material".
  const char *kind = "asset";
  AssetDocument *document = nullptr;
  CommandHistory *history = nullptr;
  AssetDocumentOps ops{};
};

/// Returns `document` to its defaults: nothing open, nothing pending.
void asset_document_clear(AssetDocument &document) noexcept;

/// True when the open asset differs from its file: a gesture is live, an
/// edit went unrecorded, or the history cursor is not at the saved
/// position. Never true while nothing is open or the asset did not load.
bool asset_document_is_dirty(const AssetDocument &document,
                             const CommandHistory &history) noexcept;

/// Marks the document as matching its file at the current history
/// position, and remembers what the file holds now.
void asset_document_mark_saved(AssetDocument &document,
                               const CommandHistory &history) noexcept;

/// Opens `virtualPath`: nothing when it is already open (its unsaved edits
/// are kept) or a prompt is already up; the prompt, deferring the open,
/// when the open asset is dirty; otherwise at once.
void asset_document_request_open(AssetDocument &document,
                                 const CommandHistory &history,
                                 const AssetDocumentOps &ops,
                                 const char *virtualPath) noexcept;

/// Closes at once when the asset is clean, otherwise arms the prompt and
/// defers the close.
void asset_document_request_close(AssetDocument &document,
                                  const CommandHistory &history,
                                  const AssetDocumentOps &ops) noexcept;

/// The bookkeeping of an ungated close: the gesture is recorded, the panel
/// hidden, the prompt dropped and the history cleared. An edit still live
/// in the asset stays there with no document tracking it.
void asset_document_close(AssetDocument &document, CommandHistory &history,
                          const AssetDocumentOps &ops) noexcept;

/// Saves the open asset: records the gesture in flight, then, unless
/// `overwrite`, refuses with diskConflict set and the file untouched when
/// the file changed on disk since it was opened, reloaded or last saved;
/// then writes it and marks the document saved. False on refusal or a
/// failed write, with lastSaveError naming why. An author's Save goes through
/// save_editor_document (editor_asset_documents.h), which first finds a file
/// that moved.
bool asset_document_save(AssetDocument &document, const CommandHistory &history,
                         const AssetDocumentOps &ops, bool overwrite) noexcept;

/// Re-reads the file over unsaved edits, which Undo brings back; false,
/// changing nothing, when nothing is open or, with lastSaveError naming the
/// file, when it cannot be read.
bool asset_document_reload(AssetDocument &document,
                           const AssetDocumentOps &ops) noexcept;

/// The prompt's Save: saves, then carries out the deferred action; a
/// failed save keeps the prompt up with lastSaveError set.
void asset_document_prompt_save(AssetDocument &document,
                                const CommandHistory &history,
                                const AssetDocumentOps &ops) noexcept;
/// The prompt's Discard: reverts the asset from its file, then carries
/// out the deferred action. A file that cannot be re-read leaves the edits
/// in the asset, logged, and the action still goes ahead.
void asset_document_prompt_discard(AssetDocument &document,
                                   const AssetDocumentOps &ops) noexcept;
/// The prompt's Cancel: drops the deferred action; the asset stays open
/// and dirty as it was.
void asset_document_prompt_cancel(AssetDocument &document) noexcept;

} // namespace engine::editor

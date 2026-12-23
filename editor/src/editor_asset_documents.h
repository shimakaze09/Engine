// Declares the editor's asset documents as one list -- the Material
// Editor's, the Particle System Editor's and the Post Profile Editor's --
// for what spans every document: undo, redo and Save go to the one that is
// the undo target, quitting or switching projects asks first while any is
// dirty, and each follows an asset the editor moves. An author's Save of any
// document, the open scene too, first finds a file that is not where it was.

#pragma once

#include <cstddef>

#include "editor_asset_document.h"

namespace engine::editor {

/// How many asset editors the editor has.
inline constexpr std::size_t kEditorAssetDocumentCount = 3U;

/// Fills `out` with every asset editor's document, in the order the quit
/// prompt names them, and returns how many it wrote (at most `capacity`).
/// Main thread.
std::size_t editor_asset_documents(AssetDocumentRef *out,
                                   std::size_t capacity) noexcept;

/// True when any asset document is dirty.
bool any_asset_document_dirty() noexcept;

/// The open asset document that is the undo target, or one whose document
/// is null when the scene is.
AssetDocumentRef asset_document_undo_target() noexcept;

/// The asset document File > Save writes: the undo target while it has
/// unsaved edits. One whose document is null when Save writes the scene, so
/// an author whose asset is saved already saves the scene with the same
/// chord.
AssetDocumentRef asset_document_save_target() noexcept;

/// For an author's document that is about to be written to a file that is not
/// there: takes the project's asset folder in, so one that another program
/// just moved or renamed is followed, and not written where it was. One that
/// was deleted keeps its path, and is written there again. Waits for the cook
/// that is running; main thread.
void find_moved_document() noexcept;

/// Saves `ref`'s asset for its author: asset_document_save, where its file is
/// now (find_moved_document).
bool save_editor_document(const AssetDocumentRef &ref, bool overwrite) noexcept;
/// The unsaved-changes prompt's Save: asset_document_prompt_save likewise.
void prompt_save_editor_document(const AssetDocumentRef &ref) noexcept;

/// Saves every dirty asset document; false at the first that fails, with
/// its lastSaveError copied into `error` (`errorSize` bytes).
bool save_dirty_asset_documents(char *error, std::size_t errorSize) noexcept;

} // namespace engine::editor

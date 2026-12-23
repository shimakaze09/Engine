// Declares the editor's asset documents as one list -- the Material
// Editor's, the Particle System Editor's and the Post Profile Editor's --
// for what spans every document: undo, redo and Save go to the one that is
// the undo target, quitting or switching projects asks first while any is
// dirty, and each follows an asset the editor moves.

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

/// Saves every dirty asset document; false at the first that fails, with
/// its lastSaveError copied into `error` (`errorSize` bytes).
bool save_dirty_asset_documents(char *error, std::size_t errorSize) noexcept;

} // namespace engine::editor

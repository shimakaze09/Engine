// Declares the editor's asset documents as one list -- the Material
// Editor's and the Particle System Editor's -- for the gates that span
// every document: undo and redo go to the one that is the undo target,
// and quitting or switching projects asks first while any is dirty.

#pragma once

#include <cstddef>

#include "editor_asset_document.h"

namespace engine::editor {

/// How many asset editors the editor has.
inline constexpr std::size_t kEditorAssetDocumentCount = 2U;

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

/// Saves every dirty asset document; false at the first that fails, with
/// its lastSaveError copied into `error` (`errorSize` bytes).
bool save_dirty_asset_documents(char *error, std::size_t errorSize) noexcept;

} // namespace engine::editor

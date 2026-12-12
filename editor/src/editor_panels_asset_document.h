// Declares what every asset editor's panel draws the same way: the
// undo-target tracking, the Save, Reload from Disk and Overwrite row with
// the last save error, and the unsaved-change prompt in front of closing
// the panel or switching it to another asset. The decisions are the
// document gate's (editor_asset_document.h); these only present them.

#pragma once

#include "editor_asset_document.h"

namespace engine::editor {

/// Inside the panel's Begin/End: focus on the panel (or a child of it)
/// makes `document` the undo target, and focus moving to another regular
/// window releases it. Menus and popups leave it as it was, so Edit > Undo
/// still reaches the asset being edited when they opened.
void track_asset_document_undo_target(AssetDocument &document) noexcept;

/// The Save and Reload from Disk buttons, Overwrite after a disk conflict,
/// and the last save error under them. Main thread, inside the panel.
void draw_asset_document_save_row(const AssetDocumentRef &ref) noexcept;

/// The Save, Discard and Cancel modal while the document's prompt is up,
/// with `popupId` as its ImGui id (title and "###" suffix). Main thread,
/// after the panel's End.
void draw_asset_document_prompt(const AssetDocumentRef &ref,
                                const char *popupId) noexcept;

} // namespace engine::editor

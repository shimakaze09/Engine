// Declares what every asset editor's window has in common: a bar over it
// that names the asset and holds Save and Reload, a body that scrolls under
// the bar, what it says when a save stopped or the asset would not open,
// the undo-target tracking, and the unsaved-change prompt in front of
// closing the window or switching it to another asset. The decisions are
// the document gate's (editor_asset_document.h); these only present them.

#pragma once

#include "imgui.h"

#include "editor_asset_document.h"

namespace engine::editor {

/// An asset editor's window.
struct AssetEditorWindow final {
  /// Its title, which is its ImGui name.
  const char *title = "";
  /// Its size in unscaled pixels when it first opens.
  ImVec2 size{};
  /// What a save changes, after "Save", in the Save button's tooltip.
  const char *saveHint = "";
};

/// Begins an asset editor's window, beside the Inspector the first time,
/// and draws its bar: the asset's symbol and file name, a dot after it
/// while it has unsaved edits, its folder, Reload from Disk, and Save,
/// which is lit only while there is something to save. Under it stands why
/// the last save or reload failed, with Reload from Disk and Overwrite
/// after a disk conflict. True when the asset loaded and its fields are to
/// be drawn; otherwise the window says that it did not. `*stayOpen` turns
/// false when the author closes it. Focus on the window, or on a child of
/// it, makes the document the undo target, and focus moving to another
/// regular window releases it; menus and popups leave it as it was, so
/// Edit > Undo still reaches the asset. A Reload replaces the buffer here,
/// so a caller takes its before-frame copy after this. Main thread, inside
/// a frame; end_asset_editor ends the window either way.
bool begin_asset_editor(const AssetEditorWindow &window,
                        const AssetDocumentRef &ref, bool *stayOpen) noexcept;

/// Ends the window begin_asset_editor began.
void end_asset_editor() noexcept;

/// Begins the part of the window that scrolls: from here to its edges,
/// under a hairline, with the window's own padding inside. It starts at its
/// top when the window opens and when it turns to another asset. Main
/// thread, between begin_asset_editor and end_asset_editor, as its last
/// part.
void begin_asset_editor_body(const AssetDocument &document) noexcept;

/// Ends the part begin_asset_editor_body began.
void end_asset_editor_body() noexcept;

/// The Save, Discard and Cancel modal while the document's prompt is up,
/// with `popupId` as its ImGui id (title and "###" suffix). Main thread,
/// after the window's end.
void draw_asset_document_prompt(const AssetDocumentRef &ref,
                                const char *popupId) noexcept;

} // namespace engine::editor

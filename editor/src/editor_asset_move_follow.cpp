// Implements what in the editor follows an asset move, declared in
// editor_asset_move_follow.h.

#include "editor_asset_move_follow.h"

#include <cstddef>
#include <cstring>

#include "editor_asset_documents.h"
#include "editor_asset_index.h"
#include "editor_asset_move_references.h"
#include "editor_material_edit.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/core/file_read.h"
#include "engine/core/vfs.h"
#include "engine/runtime/editor_asset_service.h"

namespace engine::editor {

namespace {

/// Gives the asset's project path in `path` the one `move` puts it at.
/// False, `path` as it was, when the move does not carry it.
template <std::size_t Size>
bool follow_project_path(const runtime::AssetMove &move,
                         char (&path)[Size]) noexcept {
  char moved[Size] = {};
  if (!runtime::editor_moved_asset_path(move, path, moved, Size)) {
    return false;
  }
  std::memcpy(path, moved, Size);
  return true;
}

/// Gives the path on disk in `osPath`, of an asset or of the moved folder
/// itself, the one the Assets panel lists it by after `move`. False,
/// `osPath` as it was, when the move does not carry it.
template <std::size_t Size>
bool follow_listed_path(const runtime::AssetMove &move,
                        char (&osPath)[Size]) noexcept {
  char path[kMaxAssetIndexPath] = {};
  if (!asset_virtual_path(osPath, path, sizeof(path))) {
    return false;
  }
  const bool isMovedFolder =
      move.folder && (std::strcmp(path, move.fromVirtualPath) == 0);
  char moved[Size] = {};
  if ((!isMovedFolder && !follow_project_path(move, path)) ||
      !asset_listed_path(isMovedFolder ? move.toVirtualPath : path, moved,
                         Size)) {
    return false;
  }
  std::memcpy(osPath, moved, Size);
  return true;
}

/// Lets an open asset match its file again after `rewrites` rewrote it, if
/// it matched what the file held before.
void follow_rewrite(const ReferenceRewritePlan &rewrites,
                    AssetDocument &document) noexcept {
  char osPath[kMoveDocumentPathBytes] = {};
  if (!core::vfs_resolve_os_path(document.virtualPath, osPath,
                                 sizeof(osPath))) {
    return;
  }
  for (std::size_t i = 0U; i < rewrites.count; ++i) {
    const DocumentRewrite &rewrite = rewrites.documents[i];
    if ((std::strcmp(rewrite.osPath, osPath) == 0) &&
        (document.diskFingerprint ==
         core::bytes_fingerprint(rewrite.original.get(),
                                 rewrite.originalSize))) {
      document.diskFingerprint = core::bytes_fingerprint(
          rewrite.rewritten.text.get(), rewrite.rewritten.size);
      return;
    }
  }
}

/// The asset editors: the asset each has open, the one waiting behind its
/// unsaved-changes prompt, and the open material's parent.
void follow_documents(const runtime::AssetMove &move,
                      const ReferenceRewritePlan &rewrites) noexcept {
  AssetDocumentRef documents[kEditorAssetDocumentCount] = {};
  const std::size_t count =
      editor_asset_documents(documents, kEditorAssetDocumentCount);
  for (std::size_t i = 0U; i < count; ++i) {
    AssetDocument &document = *documents[i].document;
    static_cast<void>(follow_project_path(move, document.virtualPath));
    static_cast<void>(follow_project_path(move, document.pendingOpenPath));
    follow_rewrite(rewrites, document);
  }
  static_cast<void>(
      follow_project_path(move, material_editor_state().parentVirtualPath));
}

/// The scene or template waiting behind the unsaved-changes prompt, and
/// Recent Scenes. The open scene itself is reopened where it went.
void follow_scenes(const runtime::AssetMove &move) noexcept {
  static_cast<void>(
      follow_listed_path(move, editor_session().document.pendingOpenPath));
  // From the last, so an entry dropped for one that takes its name shifts
  // only entries already seen.
  for (std::size_t i = recent_scene_count(); i > 0U; --i) {
    char before[kMaxRecentPathLength] = {};
    char after[kMaxRecentPathLength] = {};
    if (!recent_scene_os_path(recent_scene_at(i - 1U), before,
                              sizeof(before))) {
      continue;
    }
    std::memcpy(after, before, sizeof(after));
    if (follow_listed_path(move, after)) {
      recent_scenes_rename(before, after);
    }
  }
}

/// The Assets panel: the folder it lists, kept for the next session, those
/// it steps back and forward through, and the sources it shows open.
void follow_panel(const runtime::AssetMove &move) noexcept {
  ContentBrowserState &browser = editor_session().contentBrowser;
  for (std::size_t i = 0U; i < browser.navHistory.count; ++i) {
    static_cast<void>(follow_listed_path(move, browser.navHistory.entries[i]));
  }
  if (follow_listed_path(move, browser.filter.folder)) {
    content_browser_state_persist();
  }
  // An open source is kept as its path's hash, so the index, which still
  // lists the old paths, says which they are.
  for (std::size_t i = 0U; i < asset_index_count(); ++i) {
    const char *source = asset_index_entry(i)->osPath;
    if (!content_browser_expanded(browser, source)) {
      continue;
    }
    char moved[kMaxAssetIndexPath] = {};
    std::memcpy(moved, source, sizeof(moved));
    if (follow_listed_path(move, moved)) {
      content_browser_toggle_expanded(browser, source);
      if (!content_browser_expanded(browser, moved)) {
        content_browser_toggle_expanded(browser, moved);
      }
    }
  }
}

} // namespace

void follow_asset_move(const runtime::AssetMove &move,
                       const ReferenceRewritePlan &rewrites) noexcept {
  follow_documents(move, rewrites);
  follow_scenes(move);
  follow_panel(move);
  static_cast<void>(
      follow_listed_path(move, editor_session().selectedAssetPath));
}

} // namespace engine::editor

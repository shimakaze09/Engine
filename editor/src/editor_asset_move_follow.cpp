// Implements what in the editor follows an asset that moved, declared in
// editor_asset_move_follow.h: one pass over every path the editor keeps, asked
// of one move of the editor's own or of all those a refresh found.

#include "editor_asset_move_follow.h"

#include <cstddef>
#include <cstdio>
#include <cstring>

#include "editor_asset_documents.h"
#include "editor_asset_index.h"
#include "editor_asset_move_references.h"
#include "editor_material_edit.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/asset_identity.h"
#include "engine/core/file_read.h"
#include "engine/core/string_util.h"
#include "engine/core/vfs.h"
#include "engine/runtime/editor_asset_service.h"

namespace engine::editor {

namespace {

/// Whether the project has a file or a folder at `path`.
bool in_project(const char *path) noexcept {
  char osPath[kMaxAssetIndexPath] = {};
  return core::vfs_resolve_os_path(path, osPath, sizeof(osPath)) &&
         (core::os_file_exists(osPath) || core::os_directory_exists(osPath));
}

/// Whether the catalog still has an asset at project path `path`.
bool is_catalogued(const char *path) noexcept {
  char recorded[kMaxAssetIndexPath] = {};
  return runtime::editor_asset_display_path(
             runtime::editor_asset_id_for_path(path), recorded,
             sizeof(recorded)) &&
         (std::strcmp(recorded, path) == 0);
}

/// Whether the file at project path `now` can be the one the index lists at
/// `path`: both have one identity, or the index knows none there.
bool can_be_same(const char *path, const char *now) noexcept {
  const AssetIndexEntry *listed = asset_index_find(path);
  if ((listed == nullptr) || !core::asset_guid_is_valid(listed->guid)) {
    return true;
  }
  char osPath[kMaxAssetIndexPath] = {};
  content::AssetSidecar sidecar{};
  return core::vfs_resolve_os_path(now, osPath, sizeof(osPath)) &&
         (content::read_asset_sidecar(osPath, &sidecar) ==
          content::SidecarReadResult::Ok) &&
         (sidecar.guid == listed->guid);
}

/// A move the editor made, asked as OutsideMoves is.
struct EditorMove final {
  const runtime::AssetMove &move;

  /// Writes where the asset at project path `path`, or the moved folder
  /// itself, goes. False when the move does not carry it.
  bool find(const char *path, char *out, std::size_t size) const noexcept {
    if (move.folder && (std::strcmp(path, move.fromVirtualPath) == 0)) {
      return core::copy_string_strict(out, size, move.toVirtualPath);
    }
    return runtime::editor_moved_asset_path(move, path, out, size);
  }
};

/// Gives the asset's project path in `path` the one `moves` puts it at.
/// False, `path` as it was, when they do not carry it.
template <typename Moves, std::size_t Size>
bool follow_project_path(const Moves &moves, char (&path)[Size]) noexcept {
  char moved[Size] = {};
  if ((path[0] == '\0') || !moves.find(path, moved, Size)) {
    return false;
  }
  std::memcpy(path, moved, Size);
  return true;
}

/// Gives the path on disk in `osPath`, of an asset or a folder, the one the
/// Assets panel lists it by after `moves`. False, `osPath` as it was, when
/// they do not carry it.
template <typename Moves, std::size_t Size>
bool follow_listed_path(const Moves &moves, char (&osPath)[Size]) noexcept {
  char path[kMaxAssetIndexPath] = {};
  char moved[Size] = {};
  if (!asset_virtual_path(osPath, path, sizeof(path)) ||
      !follow_project_path(moves, path) ||
      !asset_listed_path(path, moved, Size)) {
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
template <typename Moves> void follow_documents(const Moves &moves) noexcept {
  AssetDocumentRef documents[kEditorAssetDocumentCount] = {};
  const std::size_t count =
      editor_asset_documents(documents, kEditorAssetDocumentCount);
  for (std::size_t i = 0U; i < count; ++i) {
    AssetDocument &document = *documents[i].document;
    static_cast<void>(follow_project_path(moves, document.virtualPath));
    static_cast<void>(follow_project_path(moves, document.pendingOpenPath));
  }
  static_cast<void>(
      follow_project_path(moves, material_editor_state().parentVirtualPath));
}

/// The scene or template waiting behind the unsaved-changes prompt, and
/// Recent Scenes.
template <typename Moves> void follow_scenes(const Moves &moves) noexcept {
  static_cast<void>(
      follow_listed_path(moves, editor_session().document.pendingOpenPath));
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
    if (follow_listed_path(moves, after)) {
      recent_scenes_rename(before, after);
    }
  }
}

/// The Assets panel: the folder it lists, kept for the next session, those
/// it steps back and forward through, and the sources it shows open.
template <typename Moves> void follow_panel(const Moves &moves) noexcept {
  ContentBrowserState &browser = editor_session().contentBrowser;
  for (std::size_t i = 0U; i < browser.navHistory.count; ++i) {
    static_cast<void>(follow_listed_path(moves, browser.navHistory.entries[i]));
  }
  if (follow_listed_path(moves, browser.filter.folder)) {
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
    if (follow_listed_path(moves, moved)) {
      content_browser_toggle_expanded(browser, source);
      if (!content_browser_expanded(browser, moved)) {
        content_browser_toggle_expanded(browser, moved);
      }
    }
  }
}

/// Everything the editor keeps by path but the open scene, which each kind of
/// move treats its own way.
template <typename Moves> void follow(const Moves &moves) noexcept {
  follow_documents(moves);
  follow_scenes(moves);
  follow_panel(moves);
  static_cast<void>(
      follow_listed_path(moves, editor_session().selectedAssetPath));
}

} // namespace

void follow_asset_move(const runtime::AssetMove &move,
                       const ReferenceRewritePlan &rewrites) noexcept {
  // The open scene is reopened where it went.
  follow(EditorMove{move});
  AssetDocumentRef documents[kEditorAssetDocumentCount] = {};
  const std::size_t count =
      editor_asset_documents(documents, kEditorAssetDocumentCount);
  for (std::size_t i = 0U; i < count; ++i) {
    follow_rewrite(rewrites, *documents[i].document);
  }
}

void OutsideMoves::add(const char *from, const char *to) {
  moved_.insert_or_assign(from, to);
}

bool OutsideMoves::find(const char *path, char *out,
                        std::size_t size) const noexcept {
  const auto exact = moved_.find(path);
  if (exact != moved_.end()) {
    return core::copy_string_strict(out, size, exact->second.c_str());
  }
  // An asset that had moved would be among the moves, so one the catalog
  // still has here is gone, whatever its neighbours did.
  if (in_project(path) || is_catalogued(path)) {
    return false;
  }
  // From the path itself up through the folders it was in: the nearest one an
  // asset left, with the rest of the asset's path as it was, went where the
  // asset did.
  const std::string whole(path);
  for (std::size_t end = whole.size(); end != std::string::npos && end > 0U;
       end = whole.rfind('/', end - 1U)) {
    const std::string folder = whole.substr(0U, end) + "/";
    const auto below = moved_.lower_bound(folder);
    if ((below == moved_.end()) || !below->first.starts_with(folder)) {
      continue;
    }
    // "/" and what followed the folder in the asset's old path.
    const std::string tail = below->first.substr(end);
    if (!below->second.ends_with(tail)) {
      return false;
    }
    const std::string now =
        below->second.substr(0U, below->second.size() - tail.size()) +
        whole.substr(end);
    return in_project(now.c_str()) && can_be_same(path, now.c_str()) &&
           core::copy_string_strict(out, size, now.c_str());
  }
  return false;
}

void follow_outside_moves(const OutsideMoves &moves) noexcept {
  follow(moves);
  char scene[kMaxDocumentPathLength] = {};
  std::snprintf(scene, sizeof(scene), "%s", scene_document_path());
  if (follow_listed_path(moves, scene)) {
    scene_document_follow_file(scene);
  }
}

} // namespace engine::editor

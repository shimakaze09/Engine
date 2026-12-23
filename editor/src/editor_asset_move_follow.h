// Declares what in the editor follows an asset that moved, by the editor's
// own hand or in another program. The asset editors' open documents, the
// Inspector's selection, the Assets panel's folders, Recent Scenes and
// whatever waits behind an unsaved-changes prompt each name an asset by its
// path, which the move changed: left as they were, a Save would write a
// stray file under the old name. Each takes the new path, as Godot's
// FileSystem dock re-points what it has loaded, its open scenes and its own
// current path (_update_resource_paths_after_move).

#pragma once

#include <cstddef>
#include <map>
#include <string>

#include "engine/runtime/asset_relocation.h"

namespace engine::editor {

struct ReferenceRewritePlan;

/// Gives everything the editor keeps by path, and `move` carries, its path
/// after the move. An open asset whose file `rewrites` rewrote matches the
/// rewritten file from now on, so its Save is no outside change; one whose
/// file had changed outside the editor before the move still conflicts.
/// Call it once the files and documents moved, and before the catalog and
/// the asset index follow, since it asks them for the old paths. Main
/// thread.
void follow_asset_move(const runtime::AssetMove &move,
                       const ReferenceRewritePlan &rewrites) noexcept;

/// Where the project's assets went that were moved or renamed outside the
/// editor, by project path, as a refresh finds them.
class OutsideMoves final {
public:
  /// Records that the asset that was at `from` is at `to`.
  void add(const char *from, const char *to);
  bool empty() const noexcept { return moved_.empty(); }
  /// Writes where the file or folder that was at `path` is now: an asset's own
  /// new path, and for a folder, or a file that is no asset of its own (a
  /// model's source), the one its folder took with the assets in it, if it is
  /// there. False when it did not move, or was deleted, or nothing says where
  /// to, or the path does not fit `size` whole. Asks the disk, the catalog and
  /// the asset index, which has to list the old paths still, for a path that
  /// is no moved asset's.
  bool find(const char *path, char *out, std::size_t size) const noexcept;

private:
  /// Old path to new.
  std::map<std::string, std::string> moved_{};
};

/// follow_asset_move for `moves`, and the open scene, which keeps what is
/// unsaved in it and saves where its file is now. Call it before the asset
/// index is rebuilt. Main thread.
void follow_outside_moves(const OutsideMoves &moves) noexcept;

} // namespace engine::editor

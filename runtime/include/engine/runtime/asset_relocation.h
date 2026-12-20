// Declares the session's half of moving an asset or a folder of assets:
// which catalogued assets a move of a project file or folder carries,
// whether one of them is named by its path somewhere a move would break,
// and, once asset_packer --move has moved the files, moving each carried
// asset's catalog record and loaded renderer entries to the new path
// under the id it already had, so nothing holding the id reloads
// or re-resolves.

#pragma once

#include <cstddef>

#include "engine/core/asset_identity.h"

namespace engine::content {
struct AssetCatalog;
} // namespace engine::content

namespace engine::renderer {
struct AssetDatabase;
} // namespace engine::renderer

namespace engine::runtime {

/// One move of a project file or folder, by virtual path.
struct AssetMove final {
  /// Where the file or folder was.
  const char *fromVirtualPath = nullptr;
  /// Where it is now: for a file, the same name in another folder.
  const char *toVirtualPath = nullptr;
  /// A file's sidecar GUID, which its cooked outputs carry and so move
  /// with it; nil for a folder, or a file with no identity.
  core::AssetGuid sourceGuid{};
  /// Whether the move is of a folder and everything under it.
  bool folder = false;
};

/// What relocate_moved_assets did.
struct AssetRelocationReport final {
  /// Carried assets whose record and entries now name the new path.
  std::size_t relocated = 0U;
  /// Carried assets whose record could not move: the new path is held by
  /// another record or does not fit. Each is named in a logged warning.
  std::size_t refused = 0U;
};

/// Writes to `outPath` the path of the first asset the move carries that
/// something names by its path, which the move would break: a script
/// (Lua names its modules by path), or an animation controller or clip a
/// document names. False when none is, which is what makes the move safe
/// to run. A document that names an asset by its AssetRef follows it
/// anywhere, so only these are a reason to refuse.
bool find_asset_named_by_path(const content::AssetCatalog &catalog,
                              const AssetMove &move, char *outPath,
                              std::size_t outPathSize) noexcept;

/// After the files moved, points the catalog record of every asset the
/// move carries at its new path (content::relocate_asset), and that
/// asset's loaded mesh, texture or material entry with it
/// (renderer::relocate_asset_sources), resolving a mesh's new OS path
/// through the mount. `database` may be null for a session with no
/// renderer. Cold: one per editor move.
AssetRelocationReport relocate_moved_assets(content::AssetCatalog *catalog,
                                            renderer::AssetDatabase *database,
                                            const AssetMove &move) noexcept;

} // namespace engine::runtime

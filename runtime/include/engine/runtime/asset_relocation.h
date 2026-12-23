// Declares the session's half of moving an asset or a folder of assets:
// which catalogued assets a move of a project file or folder carries,
// where each goes and which documents name them, so the editor can
// rewrite the paths those documents hold, and, once asset_packer --move
// has moved the files, moving each carried asset's catalog record and
// what the renderer loaded from it to the new path under the id it
// already had, so nothing holding the id re-resolves.

#pragma once

#include <cstddef>

#include "engine/content/asset_metadata.h"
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
  /// Where it is now: for a file, the same name in another folder, or a
  /// new name in the same folder, which its cooked outputs take too.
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

/// Writes to `out` where the move puts the asset a document names as
/// `virtualPath`, in canonical spelling: anything under a moved folder,
/// or a moved file, catalogued or not, and the cooked outputs beside it
/// that carry its identity, each renamed with a renamed source (what comes
/// before the part its local id is made of becomes the new stem). False when
/// the move does not carry it, or the new path does not fit. Ask it before
/// the move: it reads the record at the old path.
bool moved_asset_path(const content::AssetCatalog &catalog,
                      const AssetMove &move, const char *virtualPath,
                      char *out, std::size_t outSize) noexcept;

/// Copies to `outIds` the documents (scenes, prefabs, materials,
/// controllers) that reference an asset the move carries
/// (content::find_asset_referrers), each once, and returns how many there
/// are. A result over `maxIds` means more than fit, and only `maxIds` were
/// copied. These are the documents whose paths the move may rewrite.
std::size_t find_moved_asset_referrers(const content::AssetCatalog &catalog,
                                       const AssetMove &move,
                                       content::AssetId *outIds,
                                       std::size_t maxIds) noexcept;

/// Points what the session loaded from the catalogued asset `id`, whose
/// record already names its new path, at that path: its mesh, texture or
/// material entry (renderer::relocate_asset_sources), resolving a mesh's new
/// OS path through the mount, or the programs a surface was loaded into
/// (renderer::relocate_shader_source). `from` is the path the record had.
/// What cannot follow is logged, and loads from the new path when next
/// requested. `database` may be null for a session with no renderer. Main
/// thread.
void relocate_loaded_asset(const content::AssetCatalog &catalog,
                           renderer::AssetDatabase *database,
                           content::AssetId id, const char *from) noexcept;

/// After the files moved, points the catalog record of every asset the
/// move carries at its new path (content::relocate_asset), and what was
/// loaded from that asset with it (relocate_loaded_asset). `database` may be
/// null for a session with no renderer. Cold: one per editor move. Main
/// thread.
AssetRelocationReport relocate_moved_assets(content::AssetCatalog *catalog,
                                            renderer::AssetDatabase *database,
                                            const AssetMove &move) noexcept;

} // namespace engine::runtime

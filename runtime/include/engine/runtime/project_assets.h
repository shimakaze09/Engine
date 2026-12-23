// Declares how the open project's asset folder is taken in while its author
// works: the import of files copied, moved or renamed there with another
// program. Opening the project gives every file and folder without an identity
// of its own one before the folder is catalogued; a refresh does so again, and
// brings the catalog, what was loaded and the index of references up to date
// with the files; taking in a cook does it for the files that made. Only the
// editor does any of this: the player, a build and engine_validate take a
// project as it is.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/content/asset_identification.h"
#include "engine/runtime/asset_relocation.h"

namespace engine {
struct EngineConfig;
} // namespace engine

namespace engine::content {
struct AssetCatalog;
} // namespace engine::content

namespace engine::renderer {
struct AssetDatabase;
} // namespace engine::renderer

namespace engine::runtime {

/// What a refresh of the project's asset folder found.
struct AssetRefreshReport final {
  /// Files and folders given an identity.
  std::size_t identified = 0U;
  /// Copies that came with the identity of what they were copied of and were
  /// given one of their own, by virtual path.
  std::vector<content::IdentifiedCopy> copies{};
  /// Those that should have one of their own and were given none, as the log
  /// says.
  std::size_t failed = 0U;
  /// Materials and prefabs that wait for the first cook of the model they
  /// are named after (content::Identification::awaitingCook).
  std::size_t awaitingCook = 0U;
  /// Files another program is still writing, and new folders they are in,
  /// left for a later refresh (content::Identification::beingWritten).
  std::size_t beingWritten = 0U;
  /// Folders that could not be read, whose files were left as they are; the
  /// log names them.
  std::size_t unread = 0U;
  /// Assets new to the catalog.
  std::size_t added = 0U;
  /// Assets found at another path, each under the id it had.
  std::size_t moved = 0U;
  /// Known assets whose record took the identity their file has now.
  std::size_t reidentified = 0U;
  /// What the sidecars it wrote and changed add to the asset folder's
  /// signature (content::content_signature).
  std::uint64_t signature = 0U;
  /// False without a project, and when its asset folder itself could not be
  /// read.
  bool ok = false;
};

/// Told of one asset a refresh, or a cook taken in, found at another path,
/// after every record and what was loaded from it went where its file did. The
/// moves of one are all at once (content::RelocatedAsset). `move` lasts until
/// it returns.
using AssetMovedCallback = void (*)(const AssetMove &move, void *userData);

/// Gives every file and folder of the project's asset folder, `config`'s, an
/// identity of its own when it should have one and has none, or has that of
/// what it was copied of (content::identify_assets). Which identity each has is
/// kept from one time to the next, and from one session to the next, in the
/// project's per-user folder (core::project_data_dir); while no project is
/// named, no copy is told from its original. Logs how many it gave when it gave
/// any, and what it could not give one, by path. A sidecar that will not read,
/// and a folder that will not, is left to the walk that catalogues the folder
/// next, which names either. Reads and writes files; main thread.
content::Identification
identify_project_assets(const EngineConfig &config) noexcept;

/// Takes in what changed in the asset folder `config` names since it was
/// last catalogued into `catalog`: identities for what has none
/// (identify_project_assets), a record for each new file, and for each moved
/// one its record (content::register_mounted_assets) and loaded entries
/// (relocate_loaded_asset) at the new path, of which `moved` is told when
/// given; then records again what every document references. The record of a
/// deleted file stays, as what was loaded from it does. Leaves the engine's
/// own content and packages alone. `database` may be null for a session with
/// no renderer. For an author's action, never a frame: it walks the folder
/// and reads every document in it. Main thread.
AssetRefreshReport refresh_project_assets(content::AssetCatalog *catalog,
                                          renderer::AssetDatabase *database,
                                          const EngineConfig &config,
                                          AssetMovedCallback moved,
                                          void *userData) noexcept;

/// Catalogues what one finished cook made in the asset folder `config` names,
/// from its stamp at `stampOsPath` (content::register_cook_outputs), so a
/// source cooked for the first time is referable at once. An asset may be in a
/// file of another name since, as one is that was left out when the rest of its
/// source's files were renamed outside the editor, which the cook ends: its
/// record goes there, and its loaded entries with it, of which `moved` is told
/// when given. Then records again what the source's cooked documents
/// reference. False when the stamp cannot be read, or an output was refused or
/// claims an identity another asset holds; each is logged by path. `database`
/// may be null for a session with no renderer. Main thread.
bool take_in_cook(content::AssetCatalog *catalog,
                  renderer::AssetDatabase *database, const EngineConfig &config,
                  const char *stampOsPath, AssetMovedCallback moved,
                  void *userData) noexcept;

} // namespace engine::runtime

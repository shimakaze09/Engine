// Declares what in the editor follows an asset it moves. The asset
// editors' open documents, the Inspector's selection, the Assets panel's
// folders, Recent Scenes and whatever waits behind an unsaved-changes
// prompt each name an asset by its path, which the move changed: left as
// they were, a Save would write a stray file under the old name. Each
// takes the new path, as Godot's FileSystem dock re-points what it has
// loaded, its open scenes and its own current path
// (_update_resource_paths_after_move).

#pragma once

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

} // namespace engine::editor

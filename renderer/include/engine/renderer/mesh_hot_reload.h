// Declares mesh hot reload: the editor's poll that finds a mesh whose
// cooked generation has changed on disk -- a cook rewrote its stamp --
// and queues the staged reload that swaps the new mesh in or keeps the
// old one serving.

#pragma once

#include <cstddef>

#include "engine/renderer/asset_database.h"
#include "engine/renderer/asset_manager.h"

namespace engine::renderer {

/// Mesh records one poll_mesh_changes call checks.
inline constexpr std::size_t kMeshReloadPollSlots = 64U;

/// Checks the next kMeshReloadPollSlots mesh records in use (wanted
/// resident, Ready or Failed), resuming where the last call stopped, and
/// queues a reload (queue_mesh_reload) for each whose cooked generation
/// (content::cooked_generation_write_time) differs from the one read
/// before its last load. The next update_asset_manager runs it: a mesh
/// that loads replaces the old one, which a failure leaves serving. A mesh
/// whose file is gone keeps serving, until one of another generation is
/// there. A record no load read a generation for -- one registered with its
/// mesh already made -- takes the current one without reloading. One stat
/// per record checked, so every mesh in use is checked within
/// ceil(in use / kMeshReloadPollSlots) calls. Editor only: a player's
/// content does not change under it. Returns how many reloads it queued.
std::size_t poll_mesh_changes(AssetManager *manager,
                              AssetDatabase *database) noexcept;

} // namespace engine::renderer

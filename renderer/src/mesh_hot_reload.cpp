// Implements mesh hot reload declared in mesh_hot_reload.h.

#include "engine/renderer/mesh_hot_reload.h"

#include "engine/content/asset_staleness.h"

namespace engine::renderer {

namespace {

/// Whether `record` is a mesh something uses and the poll should watch.
bool watched(const MeshAssetRecord &record) noexcept {
  const bool settled = (record.state == content::AssetState::Ready) ||
                       (record.state == content::AssetState::Failed);
  return settled && record.requestedResident && (record.refCount > 0U) &&
         (record.sourcePath[0] != '\0');
}

} // namespace

std::size_t poll_mesh_changes(AssetManager *manager,
                              AssetDatabase *database) noexcept {
  if ((manager == nullptr) || (database == nullptr)) {
    return 0U;
  }
  constexpr std::size_t kSlots = AssetDatabase::kMaxMeshAssets;
  std::size_t queued = 0U;
  std::size_t slot = database->meshReloadCursor % kSlots;
  for (std::size_t visited = 0U, checked = 0U;
       (visited < kSlots) && (checked < kMeshReloadPollSlots);
       ++visited, slot = (slot + 1U) % kSlots) {
    if (!database->occupied[slot]) {
      continue;
    }
    ++checked;
    MeshAssetRecord &record = database->meshAssets[slot];
    if (!watched(record)) {
      continue;
    }
    const std::int64_t now =
        content::cooked_generation_write_time(record.sourcePath.data());
    if (!record.generationKnown) {
      record.generationWriteTime = now;
      record.generationKnown = true;
      continue;
    }
    // What has no file now was moved, deleted or is being replaced, not
    // edited.
    if ((now == 0) || (now == record.generationWriteTime) ||
        content::has_pending_asset_request(manager, AssetRequestType::Reload,
                                           record.id)) {
      continue;
    }
    if (queue_mesh_reload(manager, database, record.id,
                          record.sourcePath.data())) {
      ++queued;
    }
  }
  database->meshReloadCursor = static_cast<std::uint32_t>(slot);
  return queued;
}

} // namespace engine::renderer

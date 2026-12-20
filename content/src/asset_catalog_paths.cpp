// Implements the asset catalog's path side: the index from a record's
// canonical path to the record, the lookup by path, the id a path has,
// and relocation, which moves a record to a new path while it keeps its
// id. The records and the id index are asset_catalog_table.cpp's.

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "asset_catalog_storage.h"
#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/core/hash.h"
#include "engine/core/thread_affinity.h"
#include "engine/core/vfs.h"

namespace engine::content {
namespace catalog_storage {
namespace {

using CanonicalPath = char[sizeof(AssetMetadata::filePath)];

/// The slot a path key's probe starts at; the capacity is a power of two.
std::size_t path_home(std::uint64_t key, std::size_t capacity) noexcept {
  return static_cast<std::size_t>(key) & (capacity - 1U);
}

/// The path key of `record`'s stored path; zero when it names no asset.
std::uint64_t record_path_key(const AssetCatalog &catalog,
                              std::size_t record) noexcept {
  return make_path_key(record_at(catalog, record).filePath.data()).value;
}

/// The slot of `pathIndex` holding `record`, or `capacity`.
std::size_t path_slot_of(const AssetCatalog &catalog, std::size_t record,
                         std::uint64_t key) noexcept {
  const std::size_t capacity = catalog.indexCapacity;
  for (std::size_t probe = 0U, slot = path_home(key, capacity);
       probe < capacity; ++probe, slot = (slot + 1U) & (capacity - 1U)) {
    const std::uint32_t entry = catalog.pathIndex[slot];
    if (entry == 0U) {
      break;
    }
    if ((entry - 1U) == record) {
      return slot;
    }
  }
  return capacity;
}

/// True when the slot `home` hashes to lies cyclically in (gap, slot]:
/// the entry at `slot` is already as close to its home as the gap allows.
bool stays_after_gap(std::size_t gap, std::size_t slot,
                     std::size_t home) noexcept {
  return (gap <= slot) ? ((gap < home) && (home <= slot))
                       : ((gap < home) || (home <= slot));
}

} // namespace

bool canonical_record_path(const char *path, CanonicalPath &out) noexcept {
  return (path != nullptr) &&
         core::canonical_virtual_path(path, out, sizeof(out)) &&
         path_key_is_valid(make_path_key(out));
}

std::size_t find_path_record(const AssetCatalog *catalog,
                             const char *canonicalPath) noexcept {
  if ((catalog == nullptr) || (catalog->pathIndex == nullptr)) {
    return kNoRecord;
  }
  const std::uint64_t key = make_path_key(canonicalPath).value;
  if (key == 0U) {
    return kNoRecord;
  }
  const std::size_t capacity = catalog->indexCapacity;
  for (std::size_t probe = 0U, slot = path_home(key, capacity);
       probe < capacity; ++probe, slot = (slot + 1U) & (capacity - 1U)) {
    const std::uint32_t entry = catalog->pathIndex[slot];
    if (entry == 0U) {
      return kNoRecord;
    }
    CanonicalPath stored = {};
    if (canonical_record_path(record_at(*catalog, entry - 1U).filePath.data(),
                              stored) &&
        (std::strcmp(stored, canonicalPath) == 0)) {
      return entry - 1U;
    }
  }
  return kNoRecord;
}

void path_index_insert(const AssetCatalog &catalog, std::uint32_t *pathIndex,
                       std::size_t capacity, std::size_t record) noexcept {
  CanonicalPath canonical = {};
  if (!canonical_record_path(record_at(catalog, record).filePath.data(),
                             canonical)) {
    return;
  }
  const std::uint64_t key = make_path_key(canonical).value;
  std::size_t slot = path_home(key, capacity);
  while (pathIndex[slot] != 0U) {
    CanonicalPath stored = {};
    if (canonical_record_path(
            record_at(catalog, pathIndex[slot] - 1U).filePath.data(), stored) &&
        (std::strcmp(stored, canonical) == 0)) {
      return;
    }
    slot = (slot + 1U) & (capacity - 1U);
  }
  pathIndex[slot] = static_cast<std::uint32_t>(record + 1U);
}

void path_index_remove(AssetCatalog *catalog, std::size_t record) noexcept {
  const std::uint64_t key = record_path_key(*catalog, record);
  const std::size_t capacity = catalog->indexCapacity;
  if ((key == 0U) || (catalog->pathIndex == nullptr)) {
    return;
  }
  std::size_t gap = path_slot_of(*catalog, record, key);
  if (gap == capacity) {
    return;
  }
  // Backward-shift deletion: pull each later entry of the run into the
  // gap unless its home lies after the gap, so every remaining probe
  // still reaches its entry before an empty slot.
  catalog->pathIndex[gap] = 0U;
  for (std::size_t slot = (gap + 1U) & (capacity - 1U);
       catalog->pathIndex[slot] != 0U; slot = (slot + 1U) & (capacity - 1U)) {
    const std::size_t home = path_home(
        record_path_key(*catalog, catalog->pathIndex[slot] - 1U), capacity);
    if (stays_after_gap(gap, slot, home)) {
      continue;
    }
    catalog->pathIndex[gap] = catalog->pathIndex[slot];
    catalog->pathIndex[slot] = 0U;
    gap = slot;
  }
}

} // namespace catalog_storage

using catalog_storage::find_path_record;
using catalog_storage::find_record;
using catalog_storage::kNoRecord;
using catalog_storage::record_at;

const AssetMetadata *
find_asset_metadata_by_path(const AssetCatalog *catalog,
                            const char *virtualPath) noexcept {
  catalog_storage::CanonicalPath wanted = {};
  if ((catalog == nullptr) ||
      !catalog_storage::canonical_record_path(virtualPath, wanted)) {
    return nullptr;
  }
  const std::size_t record = find_path_record(catalog, wanted);
  return (record != kNoRecord) ? &record_at(*catalog, record) : nullptr;
}

AssetId asset_id_for_path(const AssetCatalog *catalog,
                          const char *virtualPath) noexcept {
  if (const AssetMetadata *record =
          find_asset_metadata_by_path(catalog, virtualPath)) {
    return record->assetId;
  }
  AssetId id = make_asset_id_from_path(virtualPath);
  if ((catalog == nullptr) || (id == kInvalidAssetId)) {
    return id;
  }
  // The path's hash is taken only by a record that moved away from this
  // path this session; a record with no path is one registered by id,
  // which is this path's asset. Each step derives a new candidate, and
  // there are no more taken ids than records.
  for (std::size_t step = 0U; step <= catalog->recordCount; ++step) {
    const std::size_t holder = find_record(catalog, id);
    if ((holder == kNoRecord) ||
        (record_at(*catalog, holder).filePath[0] == '\0')) {
      return id;
    }
    id = core::fnv1a_64_append_u64(id, step);
    if (id == kInvalidAssetId) {
      id = 1U;
    }
  }
  return kInvalidAssetId;
}

AssetRelocation relocate_asset(AssetCatalog *catalog, AssetId id,
                               const char *newVirtualPath) noexcept {
  ENGINE_ASSERT_MAIN_THREAD();
  const std::size_t record = find_record(catalog, id);
  if (record == kNoRecord) {
    return AssetRelocation::NoRecord;
  }
  catalog_storage::CanonicalPath canonical = {};
  if (!catalog_storage::canonical_record_path(newVirtualPath, canonical)) {
    return AssetRelocation::InvalidPath;
  }
  const std::size_t holder = find_path_record(catalog, canonical);
  if (holder == record) {
    return AssetRelocation::Relocated;
  }
  if (holder != kNoRecord) {
    return AssetRelocation::PathTaken;
  }
  catalog_storage::path_index_remove(catalog, record);
  write_metadata_path(&record_at(*catalog, record).filePath, canonical);
  catalog_storage::path_index_insert(*catalog, catalog->pathIndex,
                                     catalog->indexCapacity, record);
  ++catalog->generation;
  return AssetRelocation::Relocated;
}

} // namespace engine::content

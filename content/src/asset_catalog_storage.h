// Declares the asset catalog's record storage to the two files that build
// the catalog on it: asset_catalog_table.cpp owns the records and the id
// index, asset_catalog_paths.cpp the path index. Private to the content
// module; everything else reads the catalog through asset_catalog.h.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/content/asset_catalog.h"

namespace engine::content::catalog_storage {

/// Returned by find_record and find_path_record for no record.
inline constexpr std::size_t kNoRecord = static_cast<std::size_t>(-1);

/// The `record`th record; `record` is below the catalog's count.
AssetMetadata &record_at(AssetCatalog &catalog, std::size_t record) noexcept;
const AssetMetadata &record_at(const AssetCatalog &catalog,
                               std::size_t record) noexcept;

/// The record `id` has, or kNoRecord.
std::size_t find_record(const AssetCatalog *catalog, AssetId id) noexcept;

/// The record at `canonicalPath` (core::canonical_virtual_path's
/// spelling), or kNoRecord.
std::size_t find_path_record(const AssetCatalog *catalog,
                             const char *canonicalPath) noexcept;

/// Writes `path`'s canonical spelling into `out`, which holds a record's
/// path; false for a path that names no asset.
bool canonical_record_path(
    const char *path, char (&out)[sizeof(AssetMetadata::filePath)]) noexcept;

/// Indexes `record` by its path in `pathIndex`, of `capacity` slots and
/// at most half full. A record whose path names no asset, or whose path
/// another record holds, is not indexed.
void path_index_insert(const AssetCatalog &catalog, std::uint32_t *pathIndex,
                       std::size_t capacity, std::size_t record) noexcept;

/// Drops `record` from the catalog's path index; nothing when it is not
/// indexed. Called before the record's path changes.
void path_index_remove(AssetCatalog *catalog, std::size_t record) noexcept;

} // namespace engine::content::catalog_storage

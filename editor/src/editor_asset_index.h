// Declares the editor's cached content-browser asset index: a one-time
// filesystem walk with per-entry type classification, change-driven filter
// caching, and folder navigation queries. Keeps editor_panels_assets.cpp
// free of per-frame directory walks or O(assets) string scans.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/content/asset_metadata.h"
#include "engine/content/asset_type_table.h"

namespace engine::editor {

/// Bitmask bit for one asset type, used by AssetFilterState::typeMask;
/// the bit order is the asset type table's row order.
inline constexpr std::uint32_t
asset_kind_bit(content::AssetTypeTag kind) noexcept {
  return 1U << static_cast<std::uint32_t>(kind);
}
/// Type-filter mask value that accepts every asset type.
inline constexpr std::uint32_t kAssetKindMaskAll =
    (1U << content::kAssetTypeCount) - 1U;
static_assert(content::kAssetTypeCount < 32U,
              "the type filter mask holds one bit per asset type");

constexpr std::size_t kMaxAssetIndexPath = 512U;
constexpr std::size_t kMaxAssetIndexName = 160U;

/// One indexed asset: display/search fields plus its classified kind.
/// osPath is the filesystem path used for thumbnails, file reveal, and
/// scene-document open (which validates against the OS asset-root jail);
/// virtualPath is the "<mount>/<relative>" VFS form used by mesh spawn and
/// drag-drop (empty when the entry falls outside the configured mount).
struct AssetIndexEntry final {
  char osPath[kMaxAssetIndexPath] = {};
  char virtualPath[kMaxAssetIndexPath] = {};
  char name[kMaxAssetIndexName] = {};
  char folder[kMaxAssetIndexPath] = {};
  content::AssetTypeTag kind = content::AssetTypeTag::Unknown;
  /// True for the authored source of a cooked type (a .gltf beside its
  /// .mesh): browsable, but not the form the runtime loads.
  bool isSource = false;
  bool hasThumbnail = false;
  /// True when the entry has a readable sidecar of its own, the only
  /// place its labels can be kept (a cooked output has none).
  bool hasSidecar = false;
  /// The labels its sidecar carries, read by the walk.
  content::AssetLabels labels{};
};

/// Rebuilds the process-wide asset index, and the folders it lists, by
/// walking editor_asset_root() once. Cold path: called on explicit rescan and
/// editor startup, never per frame. Skips sidecar/internal files (.cookmeta,
/// .cookstamp, .checksum) and the .thumbnails cache directories. False when the
/// asset root does not exist (the index is cleared either way).
bool rebuild_asset_index() noexcept;
/// The VFS form ("<mount>/<relative>") of `osPath`, a path under the
/// editor's asset root. False, with `out` empty, when the path lies
/// outside the root or does not fit whole.
bool asset_virtual_path(const char *osPath, char *out,
                        std::size_t capacity) noexcept;
/// The folder the index walked, as a generic path; "" before the first
/// rebuild. Every folder the index lists lies under it.
const char *asset_index_root_folder() noexcept;
/// Number of currently indexed entries.
std::size_t asset_index_count() noexcept;
/// Entry at `index`, or nullptr when out of range.
const AssetIndexEntry *asset_index_entry(std::size_t index) noexcept;
/// Monotonic counter bumped by every rebuild_asset_index call so dependent
/// filter caches can detect staleness without a deep compare.
std::uint64_t asset_index_generation() noexcept;
/// Replaces the labels of the entry at `osPath` after its sidecar was
/// written, and bumps the generation so filter caches recompute. False
/// when the index has no such entry.
bool set_asset_index_labels(const char *osPath,
                            const content::AssetLabels &labels) noexcept;
/// True once rebuild_asset_index has run at least once this process.
bool asset_index_built() noexcept;
/// Drops the index and its root so the next editor session walks afresh;
/// bumps the generation so every dependent cache recomputes.
void asset_index_reset() noexcept;

/// Classifies one file through the asset type table's suffixes alone; the
/// walk never opens a file to guess its kind. Sets *outIsSource when the
/// suffix is a cooked type's authored source form. Exposed for tests.
content::AssetTypeTag classify_asset_kind(const char *osPath,
                                          bool *outIsSource = nullptr) noexcept;

/// Search/filter/navigation request evaluated against the index.
struct AssetFilterState final {
  char query[256] = {};
  std::uint32_t typeMask = kAssetKindMaskAll;
  // The folder an empty query lists; "" is the index root. A non-empty
  // query ignores it and searches the whole project, as Unity's Project
  // window and Godot's FileSystem dock do, so typing a name finds the
  // asset wherever it lives.
  char folder[kMaxAssetIndexPath] = {};

  bool operator==(const AssetFilterState &other) const noexcept;
};

/// Cached filtered result: recomputed only when the requested filter or
/// the index generation differs from what produced the cached matches.
struct AssetFilterCache final {
  std::uint64_t appliedGeneration = 0ULL;
  AssetFilterState appliedFilter{};
  bool valid = false;
  std::vector<std::size_t> matches{};
};

/// Recomputes cache->matches only when `filter` or the index generation
/// changed since the cache's last apply; returns true when a recompute
/// happened (false means the cached matches were already current).
bool refresh_asset_filter_cache(const AssetFilterState &filter,
                                AssetFilterCache *cache) noexcept;

/// True when `entry` matches `filter`: case-insensitive substring match on
/// name/virtualPath across every folder for a non-empty query, direct
/// membership in the requested folder for an empty one, and the type mask
/// either way.
bool asset_entry_matches_filter(const AssetIndexEntry &entry,
                                const AssetFilterState &filter) noexcept;

/// Cached listing of one folder's immediate child folder OS paths, sorted
/// and spelled with '/' as AssetIndexEntry::folder is, so a child opened
/// from the listing filters by the string its assets carry; an empty
/// folder included, as Unity's Project window and Godot's
/// FileSystem dock list one; recomputed only when the requested folder or the
/// index generation differs from what produced the cached children —
/// mirrors AssetFilterCache so folder-view draw code never re-walks the
/// index every frame.
struct AssetChildFolderCache final {
  std::uint64_t appliedGeneration = 0ULL;
  char appliedFolder[kMaxAssetIndexPath] = {};
  bool valid = false;
  std::vector<std::string> children{};
};

/// Recomputes cache->children only when `folder` or the index generation
/// changed since the cache's last apply; returns true when a recompute
/// happened.
bool refresh_child_folder_cache(const char *folder,
                                AssetChildFolderCache *cache) noexcept;

/// Enumerates the routed behavior for a double-click/typed Open action.
enum class AssetOpenAction : std::uint8_t {
  PlaceAsset,
  OpenScene,
  /// Opens the asset in its own editor: the Material Editor or the
  /// Particle System Editor.
  EditInPlace,
  SelectOnly,
};

/// Maps an asset type's primary action from the type table to its typed
/// Open behavior (pure — the caller performs the actual side effect
/// through the production entry point: execute_asset_instantiate for
/// PlaceAsset,
/// request_scene_open for OpenScene). The authored source of a cooked type
/// only selects: the runtime cannot load it.
AssetOpenAction resolve_asset_open_action(content::AssetTypeTag kind,
                                          bool isSource = false) noexcept;

} // namespace engine::editor

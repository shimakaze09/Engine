// Declares the editor's cached content-browser asset index: a one-time
// filesystem walk with per-entry type classification, change-driven filter
// caching, and folder navigation queries, and the conversions between an
// asset's path on disk, its path in the project and the one its row is
// listed by. Keeps editor_panels_assets.cpp free of per-frame directory
// walks or O(assets) string scans.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "engine/content/asset_metadata.h"
#include "engine/content/asset_type_table.h"
#include "engine/core/asset_identity.h"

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
/// No entry: an entry with no parent, or a source with no part to borrow a
/// thumbnail from.
inline constexpr std::size_t kNoAssetEntry = static_cast<std::size_t>(-1);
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
  /// The state of its own picture (asset_picture_state); 0 without one.
  std::uint64_t pictureState = 0U;
  /// True when the entry has a readable sidecar of its own, the only
  /// place its labels can be kept (a cooked output has none).
  bool hasSidecar = false;
  /// The labels its sidecar carries, read by the walk.
  content::AssetLabels labels{};
  /// The GUID its sidecar gives it; nil without a readable sidecar.
  core::AssetGuid guid{};
  /// The source this entry is a part of, as Unity shows a model's meshes,
  /// skeleton and clips under the model: an output the source's cook
  /// recorded (its stamp's ASSET lines), or a file that cook read beside
  /// the source and that has no sidecar of its own (a glTF's .bin). A fact
  /// the cook wrote down, never a guess from the name. kNoAssetEntry for
  /// every other entry.
  std::size_t parent = kNoAssetEntry;
  /// Where this entry's parts start in asset_index_part's order, and how
  /// many it has.
  std::size_t firstPart = 0U;
  std::size_t partCount = 0U;
  /// For a source with no thumbnail of its own, the part whose thumbnail
  /// stands for it (the model's cooked mesh); kNoAssetEntry otherwise.
  std::size_t thumbnailPart = kNoAssetEntry;
  /// For a source, the part that is its primary output, the one in its own
  /// folder when it was cooked to several by hand; kNoAssetEntry when it is
  /// not there.
  std::size_t primaryOutput = kNoAssetEntry;
  /// For a source, whether what it was cooked to was renamed outside the
  /// editor since (content::ProvenanceIndex::Entry::renamed), by its primary
  /// output: that is what the editor cooks a source to, whatever else was
  /// cooked from it by hand.
  bool cookRenamed = false;
};

/// Rebuilds the process-wide asset index, and the folders it lists, by
/// walking editor_asset_root() once. Assets and folders come by name, letter
/// case aside, in the same order on every platform. Cold path: called on
/// explicit rescan and editor startup, never per frame. Skips sidecar/internal
/// files (.cookmeta, .cookstamp, .cookjournal, .checksum) and the .thumbnails
/// cache directories. False when the asset root does not exist (the index is
/// cleared either way).
bool rebuild_asset_index() noexcept;
/// The VFS form ("<mount>/<relative>") of `osPath`, a path under the
/// editor's asset root, whose own is the mount alone. False, with `out`
/// empty, when the path lies outside the root or does not fit whole.
bool asset_virtual_path(const char *osPath, char *out,
                        std::size_t capacity) noexcept;
/// The path the index lists the project's file or folder at `path` by,
/// whether or not it lists it yet: the asset root as configured with each
/// name below it joined on, a folder's in the generic spelling. `path` is
/// its path in the project or any spelling of its path on disk. False,
/// with `out` empty, outside the asset root or when it does not fit whole.
bool asset_listed_path(const char *path, char *out,
                       std::size_t capacity) noexcept;
/// The OS path of the file or folder an agent's command names by
/// `argument`: one of the open project's by its VFS form, whatever folder
/// the editor was started in, and any other by its path from the working
/// directory. False, with `out` empty, for a path that is not relative,
/// that has a "." or ".." segment, or that does not fit whole.
bool agent_asset_os_path(const char *argument, char *out,
                         std::size_t capacity) noexcept;
/// The folder the index walked, as a generic path; "" before the first
/// rebuild. Every folder the index lists lies under it.
const char *asset_index_root_folder() noexcept;
/// The project paths of the folders the index lists, the asset root first
/// and each folder before what is in it, for a list to pick one from.
/// Valid until the next rebuild; empty before the first.
std::span<const std::string> asset_index_folders() noexcept;
/// Number of currently indexed entries.
std::size_t asset_index_count() noexcept;
/// Entry at `index`, or nullptr when out of range.
const AssetIndexEntry *asset_index_entry(std::size_t index) noexcept;
/// The entry of the asset at `path`, taken as asset_listed_path takes it,
/// or nullptr when the project lists none there. It reads the disk, so it
/// is for an author's action, never for a frame.
const AssetIndexEntry *asset_index_find(const char *path) noexcept;
/// The entry listed by exactly `osPath`, as the selection keeps it, or
/// nullptr. It reads no disk: a scan of the index, for one asset a frame.
const AssetIndexEntry *asset_index_listed(const char *osPath) noexcept;
/// The index of the `part`th part of the entry at `parent`, in index
/// order, or kNoAssetEntry when either is out of range.
std::size_t asset_index_part(std::size_t parent, std::size_t part) noexcept;
/// Monotonic counter bumped by every change to the index, a rebuild or new
/// labels, so dependent filter caches can detect staleness without a deep
/// compare.
std::uint64_t asset_index_generation() noexcept;
/// Counts the rebuilds: the same number while the index lists the same files,
/// whatever becomes of their labels and pictures.
std::uint64_t asset_index_walk() noexcept;
/// Replaces the labels of the entry at `osPath` after its sidecar was
/// written, and bumps the generation so filter caches recompute. False
/// when the index has no such entry.
bool set_asset_index_labels(const char *osPath,
                            const content::AssetLabels &labels) noexcept;
/// Reads the picture state of the entry at `osPath` again, once a picture of it
/// was made. False when the index has no such entry.
bool renew_asset_index_picture(const char *osPath) noexcept;
/// The OS path of the picture that the asset packer makes of the file at
/// `osPath`, whether or not it has.
std::string asset_picture_path(const char *osPath);
/// The number of that picture by its size and time (content::file_signature);
/// 0 when it is not there. Reads the disk.
std::uint64_t asset_picture_state(const char *osPath);
/// Whether the browser hides the file called `filename` from authors: what
/// the catalog hides (a dot-file), and the import metadata and cook
/// bookkeeping beside the content, a mesh's cooked collision hull among it,
/// as Unity hides .meta files and Godot hides .import files.
bool is_hidden_from_index(const char *filename) noexcept;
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

/// True when opening an asset of `kind` opens it somewhere: a scene as the
/// document, or an asset in its own editor. One that is placed instead, or
/// only selected, offers no Open.
bool asset_opens(content::AssetTypeTag kind, bool isSource) noexcept;

} // namespace engine::editor

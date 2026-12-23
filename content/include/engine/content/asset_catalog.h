// Declares the asset catalog: the engine's one record of what assets
// exist, where each one is, what identity it carries and what it depends
// on. Every system that names an asset — the renderer's loaders, scripts,
// the editor's browser and pickers, the scene reference resolver —
// resolves through one instance, which the engine pipeline owns. It also
// declares the mount walk that fills it with the assets a mounted
// directory holds, so a saved reference resolves to a path and a picker
// can list what exists before anything has loaded. The walk knows what an
// asset is only through the asset type table.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/content/asset_metadata.h"

namespace engine::content {

/// One document-to-asset reference the catalog has indexed
/// (asset_references.h): `document` names `target`.
struct AssetReferenceEdge final {
  AssetId document = kInvalidAssetId;
  AssetId target = kInvalidAssetId;
};

/// The engine's one record of what assets exist, keyed by AssetId. Records
/// live in pages the catalog allocates as it fills, so a record's address
/// never moves while it is held (until a clear), and an id index and a
/// path index that double as it fills keep a lookup by either a short
/// probe however many assets a project has. It grows at the cold
/// boundaries where assets are catalogued, a mount walk or a load, and
/// refuses a record, which the caller reports, only one past
/// `recordLimit` or when memory runs out. `generation` moves once per
/// write that lands — a register or replace, a tag or dependency the
/// record did not already carry, a recorded reload, a relocation, a
/// clear — and never on a refused one, so a consumer that noted it can
/// tell the catalog changed since.
///
/// An id is a session handle the catalog gives a record when it first
/// registers it: the hash of the path it was found at
/// (make_asset_id_from_path). It is not derived from the path after that,
/// so a record moved with relocate_asset keeps its id, and everything
/// holding the id (dependency edges, reload generations, the renderer's
/// loaded entries) still names it. This is Unity's split between an
/// object's per-session instance id and its GUID: the GUID (`ref`) is the
/// persistent identity, the id is this session's handle, and the path is
/// an attribute of the record. Code that has a path and wants the id asks
/// the catalog (asset_id_for_path) rather than hashing the path.
struct AssetCatalog final {
  /// The most records any catalog can hold; `recordLimit` may lower it.
  static constexpr std::size_t kMaxRecords = std::size_t{1} << 20U;
  /// Records per storage page.
  static constexpr std::size_t kPageRecords = 1024U;

  /// Records this catalog takes before refusing the next one: the full
  /// kMaxRecords unless configured lower (a test of the boundary, a
  /// platform's budget).
  std::size_t recordLimit = kMaxRecords;
  std::uint64_t generation = 0U;

  // Storage, owned by asset_catalog_table.cpp; read the catalog through
  // the functions below.
  struct Page;
  std::array<Page *, kMaxRecords / kPageRecords> pages{};
  std::size_t recordCount = 0U;
  std::uint32_t *index = nullptr;
  // The path index, owned by asset_catalog_paths.cpp: record numbers by
  // canonical path, the same capacity as the id index.
  std::uint32_t *pathIndex = nullptr;
  std::size_t indexCapacity = 0U;
  // Document references, owned by asset_references.cpp: every edge the
  // indexed documents make, grouped by nothing, scanned whole by a query.
  AssetReferenceEdge *references = nullptr;
  std::size_t referenceCount = 0U;
  std::size_t referenceCapacity = 0U;

  AssetCatalog() noexcept = default;
  AssetCatalog(const AssetCatalog &) = delete;
  AssetCatalog &operator=(const AssetCatalog &) = delete;
  ~AssetCatalog() noexcept;
};

/// How many records the catalog holds.
std::size_t asset_catalog_record_count(const AssetCatalog *catalog) noexcept;

/// The catalog's `record`th record, in the order they were first
/// registered; nullptr past the count.
const AssetMetadata *asset_catalog_record(const AssetCatalog *catalog,
                                          std::size_t record) noexcept;

/// Resets the catalog to hold nothing; every record pointer it handed out
/// is invalid afterwards.
void clear_asset_catalog(AssetCatalog *catalog) noexcept;

/// Inserts the record keyed by its assetId, or replaces the whole record
/// already there; false when the id is invalid, a string is unterminated,
/// a count exceeds its array, another record is at its path (one file is
/// one asset), the catalog is at its record limit, or the memory for one
/// more record cannot be allocated.
bool register_asset_metadata(AssetCatalog *catalog,
                             const AssetMetadata &metadata) noexcept;

/// Outcome of register_asset_metadata_if_absent.
enum class CatalogInsert : std::uint8_t {
  /// The record was added.
  Registered,
  /// The id already had a record, which is kept unchanged.
  AlreadyKnown,
  /// Refused for any reason register_asset_metadata refuses.
  Refused,
};

/// Adds the record only when its id has none, keeping the first writer's
/// record — the rule for a walk or a reference that knows less about an
/// asset than a loader that registered it.
CatalogInsert
register_asset_metadata_if_absent(AssetCatalog *catalog,
                                  const AssetMetadata &metadata) noexcept;

/// True when register_asset_metadata would take a record for `id`: it has
/// one already, or the catalog is below its record limit. Lets a caller that
/// must write several things together check the catalog's part before writing
/// any.
bool can_register_asset_metadata(const AssetCatalog *catalog,
                                 AssetId id) noexcept;

/// Finds the matching record for the id; nullptr when absent.
const AssetMetadata *find_asset_metadata(const AssetCatalog *catalog,
                                         AssetId id) noexcept;

/// Finds the record at `virtualPath`, compared by canonical spelling, so
/// "assets//a.png" finds "assets/a.png"; nullptr when no record is there
/// or the path is not canonicalizable. Checks the stored path itself, so
/// two paths whose keys collide never answer for each other. When two
/// records were registered at one path, the first answers.
const AssetMetadata *
find_asset_metadata_by_path(const AssetCatalog *catalog,
                            const char *virtualPath) noexcept;

/// The id of the asset at `virtualPath`: the record's when the catalog
/// holds one there, otherwise the id a record registered there now would
/// be given, which is the path's hash unless a record moved away from
/// that path still holds it (then a value derived from it that no record
/// holds). kInvalidAssetId for a path that names no asset. Every
/// production caller that has a path and wants an id asks this, never
/// make_asset_id_from_path, so an asset that moved this session is still
/// found by its new path.
AssetId asset_id_for_path(const AssetCatalog *catalog,
                          const char *virtualPath) noexcept;

/// Outcome of relocate_asset.
enum class AssetRelocation : std::uint8_t {
  /// The record's path changed; its id and everything else stayed.
  Relocated,
  /// The catalog holds no record for the id.
  NoRecord,
  /// The new path names no asset, or does not fit a record whole.
  InvalidPath,
  /// Another record is at the new path already.
  PathTaken,
};

/// Moves the record for `id` to `newVirtualPath` in place: the path and
/// the path index change, while the id, the identity, tags, dependency
/// and reference edges and the reload generation stay, so nothing holding
/// the id has to follow. The files are moved first (asset_packer --move);
/// this is the catalog's half. A record already at `newVirtualPath` is
/// left as it is and reported Relocated. Anything other than Relocated
/// leaves the catalog unchanged; the catalog's generation moves when the
/// path did, and on nothing else.
AssetRelocation relocate_asset(AssetCatalog *catalog, AssetId id,
                               const char *newVirtualPath) noexcept;

/// Finds the record whose persistent identity is `ref`; nullptr when no
/// catalogued asset carries it. This is the resolution a saved reference
/// goes through: the GUID answers "which asset", the record answers
/// "where it is now", so a rename or a move costs the reference nothing.
///
/// Linear over the catalog, and deliberately so: it runs when a document
/// loads, never per frame, and a reference that resolves to a path is
/// then addressed by that path's id.
const AssetMetadata *find_asset_metadata_by_ref(const AssetCatalog *catalog,
                                                const AssetRef &ref) noexcept;

/// Reports every pair of catalogued assets that claim one GUID, writing
/// up to `capacity` offending records into `outRecords` and returning how
/// many exist. A duplicate is an error to report, never to resolve:
/// picking a winner would silently rebind references somebody wrote.
std::size_t find_duplicate_guid_records(const AssetCatalog *catalog,
                                        const AssetMetadata **outRecords,
                                        std::size_t capacity) noexcept;

/// Adds a tag to the id's metadata; false when unknown or tags full.
bool add_asset_tag(AssetCatalog *catalog, AssetId id, const char *tag) noexcept;

/// Removes a tag from the id's metadata; false when the id is unknown or
/// does not carry it.
bool remove_asset_tag(AssetCatalog *catalog, AssetId id,
                      const char *tag) noexcept;

/// True when the id's metadata carries the tag.
bool asset_has_tag(const AssetCatalog *catalog, AssetId id,
                   const char *tag) noexcept;

/// Collects up to maxIds ids carrying the tag; returns the count.
std::size_t query_assets_by_tag(const AssetCatalog *catalog, const char *tag,
                                AssetId *outIds, std::size_t maxIds) noexcept;

/// Collects up to maxIds ids of the given type; returns the count.
std::size_t query_assets_by_type(const AssetCatalog *catalog,
                                 AssetTypeTag typeTag, AssetId *outIds,
                                 std::size_t maxIds) noexcept;

/// Searches every catalogued asset of `typeTag` for a file path containing
/// `query`, ignoring ASCII case ("" or null matches each one), and returns
/// how many match in all, which may exceed maxIds. Writes the maxIds
/// matches whose paths sort first, in byte order, so a capped answer names
/// the same assets on every machine whatever order the mount walk found
/// them in. The filter runs inside the search, as Unity's FindAssets and
/// Unreal's asset registry filter do, so no asset is out of reach of a
/// query however many share its type. Cost: one pass over the records plus
/// a binary insertion per kept match.
std::size_t find_assets_of_type(const AssetCatalog *catalog,
                                AssetTypeTag typeTag, const char *query,
                                AssetId *outIds, std::size_t maxIds) noexcept;

/// Copies up to maxIds direct dependencies of the id; returns the count.
std::size_t get_dependencies(const AssetCatalog *catalog, AssetId id,
                             AssetId *outIds, std::size_t maxIds) noexcept;

/// Records a directed dependency edge id -> depId; false when full.
bool add_asset_dependency(AssetCatalog *catalog, AssetId id,
                          AssetId depId) noexcept;

/// Copies up to maxIds ids of the catalogued assets that depend directly
/// on `id` into outIds and returns how many there are, which may exceed
/// maxIds. An asset depends on `id` when its dependency list records it or,
/// for a document, when the document references it (asset_references.h);
/// each dependent counts once. The catalog stores edges forward only, so
/// this scans every record's list and the reference table, for a change or
/// an edit, never per frame. Scanning keeps the answer exact with no second
/// index to fall out of step and no cap on how many assets share a
/// dependency.
std::size_t find_asset_dependents(const AssetCatalog *catalog, AssetId id,
                                  AssetId *outIds, std::size_t maxIds) noexcept;

/// Called once per dependent an asset change reaches. `dependent` is the
/// asset to bring up to date; `cause` is the asset it records a dependency
/// on that changed, the changed asset itself or a dependent visited before.
using AssetChangeVisitor = void (*)(AssetId dependent, AssetId cause,
                                    void *userData);

/// Tells everything that depends on `changed` (as find_asset_dependents
/// counts a dependent), directly or through other assets, that it changed:
/// calls `visit` once per catalogued dependent,
/// breadth first, so a dependent is visited after the asset it was reached
/// through. A dependent reached along several paths is visited once, and a
/// cycle ends. `changed` itself need not be catalogued -- a file a cooked
/// asset was built from is a dependency without a record of its own. The
/// visitor must not register, replace or clear catalog records. Returns
/// how many dependents were visited; the catalog is read, never written,
/// so its generation does not move.
std::size_t notify_asset_changed(const AssetCatalog *catalog, AssetId changed,
                                 AssetChangeVisitor visit,
                                 void *userData) noexcept;

// --- Reload contract ---
//
// Every hot reload of an asset, whatever its type, is one transaction in
// this order: prepare the replacement (read and parse it) without
// touching live state; validate it; then either roll back, leaving the
// live data and every counter exactly as they were, or commit (swap the
// replacement in), record the reload with note_asset_reloaded, and tell
// the asset's dependents with notify_asset_changed. Recording comes before
// notifying so a dependent that looks sees the new generation. Nothing
// observable happens before validation, and a commit happens exactly
// once. Materials, textures, meshes, sounds, watched scripts and entity
// modules follow it; a sound's only dependents holding its data are the
// Audio Sources its reload restarts, so it notifies no catalogued one. Shader
// programs are not catalogued, so their reload keeps its own counter
// (renderer::shader_reload_epoch) with the same rule.

/// How many reloads of `id` have committed since it was catalogued: zero
/// for an asset never reloaded, and for one the catalog does not hold. A
/// consumer that noted it can tell the data it holds was replaced.
std::uint32_t asset_reload_generation(const AssetCatalog *catalog,
                                      AssetId id) noexcept;

/// Records a committed reload of `id`: its reload generation moves by
/// exactly one, and the catalog's generation with it. Only a reload that
/// committed calls this. False, with nothing moved, when the catalog does
/// not hold the id.
bool note_asset_reloaded(AssetCatalog *catalog, AssetId id) noexcept;

/// Loads an asset and all its dependencies depth-first, dependency-first,
/// invoking loadCallback exactly once per distinct asset in dependency
/// order (callers reach their own state through userData), so a shared
/// dependency is never loaded twice however wide the graph. False on a
/// cycle, excessive depth, a failed callback, or a graph that reaches more
/// ids the catalog holds no metadata for than the traversal can remember —
/// that limit is reported rather than met by repeating a load.
bool load_with_dependencies(AssetCatalog *catalog, AssetId rootId,
                            bool (*loadCallback)(AssetId id, void *userData),
                            void *userData) noexcept;

// --- Mount walk ---

/// What one mount walk did, for the caller's log line and for tests.
struct MountRegistration final {
  /// Files registered by this walk.
  std::size_t registered = 0U;
  /// Files whose path already had a record, which is kept.
  std::size_t alreadyKnown = 0U;
  /// Of those, the ones whose record took the identity its file carries
  /// now: a file given its sidecar since, or one whose sidecar changed.
  std::size_t reidentified = 0U;
  /// Files whose record was at another path, and followed them to theirs
  /// under the id it had.
  std::size_t relocated = 0U;
  /// Files that are not a runtime asset form: unclassified suffixes, the
  /// authored source of a cooked type, hidden entries.
  std::size_t skipped = 0U;
  /// Files refused with a diagnostic: the catalog is full or the virtual
  /// path does not fit a record whole.
  std::size_t refused = 0U;
  /// Registered files that came out with no persistent identity: a
  /// source whose sidecar is absent, unreadable or malformed, or what a cook
  /// made that no cook stamp claims. Each is named in a diagnostic.
  std::size_t unidentified = 0U;
  /// Registered files that have none yet and are about to get one: those a
  /// cook that has not finished may have made (DocumentMaker::UnfinishedCook
  /// in asset_provenance.h), each named as news rather than as an error, and
  /// those with no sidecar in a mount whose files were just given theirs
  /// (MountWalk::identified).
  std::size_t awaitingIdentity = 0U;
  /// Registered files sharing a full AssetRef with another. Every path
  /// in every colliding set is named; the walk never picks a winner and
  /// never regenerates an identity to break the tie.
  std::size_t duplicateRefs = 0U;
  /// Registered paths that differ from another only by letter case: one
  /// file on Windows and macOS, two on Linux, so the project builds for
  /// one teammate and not another.
  std::size_t caseCollisions = 0U;
  /// False when the mount did not index cleanly — any file refused, any
  /// of the four counts above non-zero, or a folder not readable to its
  /// end. The records that were readable are still in the catalog, so a
  /// caller can show the project while refusing to cook or package it.
  bool ok = false;
};

/// A record a walk, or taking in a cook, moved. The moves of one are all at
/// once, since files may have taken one another's names: what else is kept by
/// path is looked up in the whole list once, and not taken through it one move
/// after another.
struct RelocatedAsset final {
  AssetId id = kInvalidAssetId;
  /// The virtual paths the record had and has.
  std::string from{};
  std::string to{};
  /// Whether it made way rather than followed its file: another asset's file
  /// is at `from` now, its own is gone, and there is none at `to`.
  bool replaced = false;
};

/// The virtual path the file of the asset `record` was last found at: the
/// record's own, or `from` for one that made way (RelocatedAsset::replaced).
/// Cold path: it allocates.
std::string last_found_path(const AssetMetadata &record);

/// How a mount is walked.
struct MountWalk final {
  /// Whether its files were given their identities just before
  /// (identify_assets). One with no sidecar is no error then: it was named
  /// when it could not be given one, or it came since, as a copy under way
  /// brings the next file, and the walk after the next identification finds it
  /// with its own.
  bool identified = false;
  /// Takes the records the walk moved, when given.
  std::vector<RelocatedAsset> *relocated = nullptr;
};

/// Whether `relative`, a path below a content root with '/' or '\\'
/// separators, lies outside the content: some component starts with '.'
/// (a dot-file, or a dot-folder such as the `.thumbnails` cache) or ends
/// with '~' (a folder shipped beside the content without being part of
/// it, as Unity never imports "Samples~"; the engine's project template
/// is one). Every walk that decides what is content asks this one
/// question, so they cannot disagree: the mount walk below, identification
/// (asset_identification.h), cook stamps, the asset browser and the path
/// pickers. False for null or an empty path. Pure.
bool is_hidden_content_path(const char *relative) noexcept;

/// is_hidden_content_path for the folders `relative` goes through, leaving
/// out its last component.
bool is_in_hidden_content_folder(const char *relative) noexcept;

/// Registers every runtime-form asset file under `osRoot` as
/// `mountPrefix/<relative path>`, typed by the asset type table: the
/// cooked form of a cooked or derived type, the authored form of a source
/// type. A path is_hidden_content_path hides is skipped. Never registers a
/// path that would not fit a record whole. A cooked output records, as its
/// dependencies, the files its cook stamp says the cook read beside the source
/// (a glTF's external buffers and images), so a change to one reaches it
/// through notify_asset_changed.
///
/// Validates identity as it goes and fails closed: an asset with no
/// identity, two assets claiming one (in this mount, or one here and one
/// in a mount catalogued earlier), and two paths differing only by case
/// are each reported by path and clear `ok`. Indexing is where
/// these have to be caught — the CI gate catches them before they are
/// committed, but a project assembled on a machine is not obliged to
/// have gone through CI, and silently accepting a nil identity means a
/// reference that resolves to nothing much later, with nothing to say
/// why.
///
/// Walking a mount again brings the catalog up to date with its files. A
/// new file gets a record. A file moved or renamed together with its
/// sidecar (or, a cook's outputs, with their stamp) keeps the record and the
/// id it had, which follow it as relocate_asset says, whatever was at its new
/// path before: files that took one another's names each keep their own. Each
/// record that moved is listed in `how.relocated` when given, so what was
/// loaded from it can follow too. A record at a file's path is kept
/// otherwise, and takes the identity the file carries, unless another asset
/// has that one. The record of a file that is gone stays, but goes to a path
/// no file is found at when its own is taken: by a file that moved there, or
/// by what another model was cooked to while the one it is of is still in the
/// mount, whose next cook makes it again.
///
/// A folder that cannot be read is named in a Warning and leaves out only
/// what is in it. Returns zero counts with `ok` false when either argument is
/// null or the root is no folder.
MountRegistration register_mounted_assets(AssetCatalog *catalog,
                                          const char *mountPrefix,
                                          const char *osRoot,
                                          const MountWalk &how = {}) noexcept;

/// Catalogues what one finished cook produced: every output the stamp at
/// `stampOsPath` lists, under `osRoot`, mounted as `mountPrefix`. Each
/// output gets the record register_mounted_assets would give it (the
/// identity and dependency edges the stamp recorded), so a source cooked
/// for the first time is referable at once rather than at the next
/// project open, without walking the mount again. A record already held
/// is kept, takes the identity the stamp gives it, and is counted as
/// already known, unless it makes way for the output as in a walk; an output
/// the stamp names that is not on disk is skipped. A source with a new name may
/// cook to outputs of that name: the record of one whose former file is gone
/// follows it, as in a walk, and is listed in `relocated` when given. Identity
/// is validated as the walk does, against what the catalog held before: an
/// output claiming an identity another record holds is reported by path and
/// clears `ok`.
///
/// Returns zero counts with `ok` false when an argument that may not be is
/// null or empty or the stamp cannot be read.
MountRegistration register_cook_outputs(
    AssetCatalog *catalog, const char *mountPrefix, const char *osRoot,
    const char *stampOsPath,
    std::vector<RelocatedAsset> *relocated = nullptr) noexcept;

/// The primitive meshes that ship with the engine under "builtin://".
/// They carry no sidecar and no file, so no mount walk finds them; the
/// engine builds their geometry at boot and a validator, which builds
/// none, still has to know they exist.
enum class BuiltinMesh : std::uint8_t {
  Plane,
  Cube,
  Sphere,
  Cylinder,
  Capsule,
  Pyramid,
  GrassTuft,
  Count,
};

/// The virtual path of a built-in mesh ("builtin://cube"); nullptr for a
/// value outside the enum.
const char *builtin_mesh_path(BuiltinMesh mesh) noexcept;

/// Catalogues a built-in mesh as a Mesh record under its path, identified
/// by builtin_asset_guid of that path, so a saved reference to it resolves.
/// A record the id already has is kept. False for a value outside the
/// enum or a full catalog.
bool register_builtin_mesh_record(AssetCatalog *catalog,
                                  BuiltinMesh mesh) noexcept;

} // namespace engine::content

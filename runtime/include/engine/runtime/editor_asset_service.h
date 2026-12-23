// What the editor asks of the runtime's assets while the runtime runs:
// mesh loads and bounds, catalog searches, identities and labels,
// material documents, reference indexing and moves. The pipeline publishes
// its asset service and mesh registry here; every call answers "nothing"
// when none is published.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine/content/asset_metadata.h"
#include "engine/content/asset_references.h"
#include "engine/content/source_contents.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/material.h"
#include "engine/renderer/material_parameter_values.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/program_parameters.h"
#include "engine/runtime/asset_relocation.h"
#include "engine/runtime/project_assets.h"

namespace engine::runtime {

struct EngineAssetDatabaseService;

/// Publishes (or clears, with nullptr) the pipeline's asset service so
/// editor authoring can request asset loads while the runtime is active.
void set_editor_asset_service(EngineAssetDatabaseService *service) noexcept;
/// Publishes (or clears, with nullptr) the pipeline's GPU mesh registry,
/// alongside the asset service, so the editor can read a loaded mesh's
/// bounds.
void set_editor_mesh_registry(
    const renderer::GpuMeshRegistry *registry) noexcept;
/// The object-space bounds (centre, half extents) of mesh asset
/// `meshAssetId`, read without counting as a use of it; false, outputs
/// untouched, when no asset service or registry is published or the mesh
/// is not loaded yet.
bool editor_mesh_local_bounds(std::uint64_t meshAssetId, math::Vec3 *outCenter,
                              math::Vec3 *outHalfExtents) noexcept;
/// Requests an async mesh load for an editor-authored reference by virtual
/// path and returns the path-derived asset id; 0 when no runtime asset
/// service is published, the path cannot resolve, or the request fails.
std::uint64_t editor_request_mesh_asset(const char *virtualPath) noexcept;

/// One asset-picker search hit: a stable id plus its registered display
/// path, so the Inspector's asset reference pickers can search
/// and select by name/path instead of a raw numeric id.
struct EditorAssetSearchResult final {
  content::AssetId assetId = content::kInvalidAssetId;
  char path[260] = {};
};

/// Most hits one editor_query_assets call writes.
inline constexpr std::size_t kMaxEditorAssetSearchResults = 256U;

/// Searches every catalogued asset of `typeTag` whose registered file path
/// contains `query` as a case-insensitive substring ("" matches every one,
/// however many there are), through content::find_assets_of_type. Writes
/// up to maxResults hits (at most kMaxEditorAssetSearchResults), those
/// whose paths sort first, and returns the count written; `outMatchCount`,
/// when given, receives how many assets match in all, so a picker can say
/// how many it is not showing. Returns 0 (no results, not an error) when no
/// runtime asset service is published yet.
std::size_t editor_query_assets(content::AssetTypeTag typeTag,
                                const char *query,
                                EditorAssetSearchResult *outResults,
                                std::size_t maxResults,
                                std::size_t *outMatchCount) noexcept;
/// Display path for a known asset id; false (outPath left untouched) when
/// the id is not registered in the asset database -- the signal an asset
/// reference picker uses to render its broken-reference state.
bool editor_asset_display_path(std::uint64_t assetId, char *outPath,
                               std::size_t outPathSize) noexcept;
/// The persistent identity the catalog holds for a known asset id, or a
/// nil reference when the id is unregistered or the asset was never
/// imported. An editor gesture that points a component at an asset stores
/// this beside the id, because the id is where the bytes are this session
/// and the reference is what a saved document names.
core::AssetRef editor_asset_ref(std::uint64_t assetId) noexcept;
/// The id the catalog gives the asset `ref` names this session, or 0 when
/// it names none: what a picker shows for a field that saves only the
/// reference.
std::uint64_t editor_asset_id(const core::AssetRef &ref) noexcept;
/// The id the catalog gives the asset at `virtualPath` this session
/// (content::asset_id_for_path), which an asset moved this session keeps
/// from where it was first catalogued; the path's hash when no service is
/// published, and 0 for a path that names no asset.
std::uint64_t editor_asset_id_for_path(const char *virtualPath) noexcept;
/// moved_asset_path on the published catalog: where `move` puts the
/// asset named `virtualPath`. False when no service is published.
bool editor_moved_asset_path(const AssetMove &move, const char *virtualPath,
                             char *out, std::size_t outSize) noexcept;
/// find_moved_asset_referrers on the published catalog, writing each
/// document's virtual path, null-terminated, into consecutive
/// `pathSize`-byte slots of `outPaths`. Returns how many there are; a
/// result over `maxPaths` means more than fit. 0 when no service is
/// published.
std::size_t editor_moved_asset_referrers(const AssetMove &move, char *outPaths,
                                         std::size_t pathSize,
                                         std::size_t maxPaths) noexcept;
/// relocate_moved_assets on the published catalog and asset database, once
/// asset_packer --move has moved the files; an empty report when no
/// service is published.
AssetRelocationReport editor_relocate_moved_assets(const AssetMove &move) noexcept;
/// What the cook made of every primitive of the model source at OS path
/// `sourceOsPath`, from the published catalog
/// (content::read_source_contents_of); Missing when no service is
/// published. Cold path: the import inspector reads it once a selection.
bool editor_source_contents(const char *sourceOsPath,
                            content::SourceContents *out) noexcept;
/// The OS path of the model source at OS path `sourceOsPath`'s primary
/// output, from the published catalog
/// (content::find_primary_output_os_path): where a reimport writes it.
/// False, `out` empty, when no service is published or the source has
/// none catalogued yet.
bool editor_primary_output_os_path(const char *sourceOsPath, char *out,
                                   std::size_t size) noexcept;

/// Moves the catalog's tags for the asset at `virtualPath` from the labels
/// `before` to `after`, as a label edit in the editor does: a label only in
/// `before` is removed, one only in `after` is added, and any other tag
/// the record carries stays. False, changing nothing, when no runtime asset
/// service is published or the catalog does not know the asset; the
/// sidecar, which the edit already wrote, stays the source of truth and
/// the next mount reads it.
bool editor_retag_asset(const char *virtualPath,
                        const content::AssetLabels &before,
                        const content::AssetLabels &after) noexcept;

/// Why establishing an asset's identity did not succeed, so a caller can
/// tell "already had one" from a fault it must report and roll back.
enum class EditorIdentityResult : std::uint8_t {
  /// The sidecar was written and the asset catalogued under it.
  Created,
  /// A readable sidecar was already there; nothing was changed.
  AlreadyIdentified,
  /// A sidecar exists but will not read. Never replaced: minting a new
  /// identity over one that may still be referenced would break every
  /// reference to the asset instead of reporting a repairable file.
  SidecarUnusable,
  /// Minting or the staged sidecar write failed.
  WriteFailed,
};

/// Gives the asset at `osPath` a persistent identity if it has none,
/// writing its source-side sidecar and catalouging it so a reference to
/// it resolves in this session rather than after a restart.
///
/// An editor gesture that creates a referenceable asset calls this in the
/// same save transaction that writes the asset: an asset the editor
/// generated must not need the author to run a tool afterwards before it
/// can be referenced at all.
EditorIdentityResult
editor_establish_asset_identity(const char *osPath) noexcept;

/// Records in the catalog the references the document at `osPath` (under
/// the project's asset root) makes, replacing what it held for it. The
/// editor calls it after it writes a document (a saved scene, a created
/// asset; a saved material is indexed by editor_save_material), so
/// dependency queries follow the file as saved; a document that will not
/// read is logged and keeps no references.
void editor_index_document_references(const char *osPath) noexcept;

/// take_in_cook on the published catalog and asset database, for the cook
/// that wrote `outputOsPath`, a cooked output under the project's asset root
/// with its stamp beside it: a source the editor cooked for the first time can
/// be placed and referenced at once. The editor calls it when a reimport
/// succeeds. False, too, when no runtime asset service is published or the
/// stamp's path is too long, which is logged.
bool editor_catalog_cook(const char *outputOsPath, AssetMovedCallback moved,
                         void *userData) noexcept;

/// refresh_project_assets on the published catalog and asset database, for
/// the open project: takes in the files added, moved or renamed in its asset
/// folder since. The report's `ok` is false when no runtime asset service is
/// published or no project is open.
AssetRefreshReport editor_refresh_assets(AssetMovedCallback moved,
                                         void *userData) noexcept;

/// The assets of the open project that its documents use and whose file is
/// gone, as the files are now, or with `source` only what that source was
/// cooked to (content::find_missing_assets); none when no runtime asset
/// service is published. For an author's action or once after the project's
/// files changed, never a frame.
std::vector<content::MissingAsset>
editor_missing_assets(const core::AssetGuid *source = nullptr);

// --- Material editor bridge ---
//
// The material editor panel (editor/) never touches renderer::AssetDatabase
// directly -- it goes through these functions, matching the asset-picker
// bridge above, so the editor stays behind the published-service seam even
// though editor->runtime->renderer is otherwise a legal dependency
// direction.

/// Full editable state of one material asset: resolved scalar/vector
/// params, alpha mode/cutoff, UV transform, texture-slot references, and
/// the parent path (hasParent=false when it has none). found=false when no
/// runtime asset service is published or the file fails to load/parse (the
/// caller's existing buffer, if any, should keep displaying rather than be
/// cleared -- the same "malformed reload preserves previous state" contract
/// reload_material_asset already gives the loader layer).
struct EditorMaterialState final {
  bool found = false;
  content::AssetId materialId = content::kInvalidAssetId;
  renderer::Material params{};
  renderer::MaterialTextureSlots textureSlots{};
  /// The parameter values the material authors itself
  /// (renderer::MaterialParameterValues), not its parent's.
  renderer::MaterialParameterValues parameters{};
  /// The values its parent chain resolves to, which apply where it
  /// authors none; empty without a parent.
  renderer::MaterialParameterValues inheritedParameters{};
  char parentVirtualPath[260] = {};
  bool hasParent = false;
};

/// Loads (if not already loaded) `virtualPath` and returns its current
/// editable state.
EditorMaterialState editor_load_material(const char *virtualPath) noexcept;

/// The current state of the material `materialId` names when it is loaded,
/// found=false otherwise or without a published asset service. Never reads
/// a file, so a panel may ask every frame. Main thread.
EditorMaterialState editor_loaded_material(content::AssetId materialId) noexcept;

/// Writes `params`/`textureSlots` directly into the live asset database
/// record (renderer::edit_material_asset), so the very next frame's render
/// prep and resolve_material_textures reflect the edit: the material
/// editor's live viewport feedback. A field that changes becomes one the
/// material overrides, and every material inheriting from it follows the
/// edit. Never touches disk; call editor_save_material to persist. False
/// when the id is not a loaded material or no runtime asset service is
/// published.
bool editor_set_material_params(
    content::AssetId materialId, const renderer::Material &params,
    const renderer::MaterialTextureSlots &textureSlots) noexcept;

/// What program `programId` declares (renderer::program_parameter_store),
/// read-only; null for an id past kMaxParameterPrograms. Main thread; the
/// pointer stays valid for the process.
const renderer::ProgramParameterLayout *
editor_program_parameters(std::uint8_t programId) noexcept;

/// Sets the parameter values the material authors itself, live
/// (renderer::set_material_parameter_values): the next frame binds them,
/// and every material inheriting from it follows. Never touches disk.
/// False when the id is not a loaded material, every parameter slot is
/// taken, or no service is published.
bool editor_set_material_parameters(
    content::AssetId materialId,
    const renderer::MaterialParameterValues &values) noexcept;

/// The material's override bits (renderer::material_field), for an undo
/// step to restore; material_field::kAll when unknown or no service is
/// published.
std::uint16_t editor_material_overrides(content::AssetId materialId) noexcept;

/// Sets the live record to exactly `params`/`textureSlots`/`overrides`
/// (renderer::restore_material_asset): an undo or redo, which restores
/// which fields the material authors along with their values. False when
/// the id is not a loaded material or no service is published.
bool editor_restore_material(content::AssetId materialId,
                             const renderer::Material &params,
                             const renderer::MaterialTextureSlots &textureSlots,
                             std::uint16_t overrides) noexcept;

/// Persists the live in-memory state for `virtualPath` to disk via
/// save_material_asset (staged atomic write): a failure (including an
/// unresolvable texture-slot path) leaves the previous file on disk
/// completely untouched. `parentVirtualPath` may be null/empty for no
/// parent; with one, only the material's overrides are written.
bool editor_save_material(const char *virtualPath,
                          const char *parentVirtualPath) noexcept;

/// Writes a new material with the engine's default parameters and no
/// parent or textures at the OS path behind `virtualPath`, through
/// save_material_asset (staged atomic write). The caller has made sure
/// nothing is there. False, with nothing written, without an asset service
/// or when the write fails.
bool editor_create_material(const char *virtualPath) noexcept;

/// Re-reads `virtualPath` from disk (reload_material_asset) and, on
/// success, returns the freshly loaded state with found=true. On failure
/// the live in-memory record is left exactly as it was (reload_material_
/// asset's contract) and this returns found=false -- the caller should keep
/// displaying its existing buffer rather than clearing it.
EditorMaterialState editor_reload_material(const char *virtualPath) noexcept;

} // namespace engine::runtime

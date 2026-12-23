// The editor's requests of the runtime's assets: mesh loads, catalog
// searches and identities, labels, material documents and reference
// indexing, served by the asset service and mesh registry the pipeline
// publishes while it runs.

#include "engine/runtime/editor_asset_service.h"
#include "engine/core/string_util.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_references.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_streaming.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/cook_contract.h"
#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/engine_config.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/material_inheritance.h"
#include "engine/renderer/material_loader.h"
#include "engine/renderer/material_writer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/program_parameters.h"
#include "engine/runtime/service_registry.h"
#include "mesh_reference_resolution.h"

namespace engine::runtime {

namespace {

EngineAssetDatabaseService *g_editorAssetService = nullptr;
const renderer::GpuMeshRegistry *g_editorMeshRegistry = nullptr;

/// The catalog's virtual path for the file at `osPath` under the project's
/// asset root: "<mount>/<path relative to the root>", '/'-separated. False
/// when it does not fit `capacity`.
bool catalog_virtual_path(const char *osPath, char *out,
                          std::size_t capacity) noexcept {
  const char *root = active_config().assetRoot;
  const char *mount = active_config().assetMount;
  const std::size_t rootLength = std::strlen(root);
  // The path is under the asset root (the caller's jail check proved it),
  // so the mount-relative spelling is what the catalog keys on.
  const char *relative = osPath;
  if ((rootLength > 0U) && (std::strncmp(osPath, root, rootLength) == 0)) {
    relative = osPath + rootLength;
    while ((*relative == '/') || (*relative == '\\')) {
      ++relative;
    }
  }
  const int written = std::snprintf(out, capacity, "%s/%s", mount, relative);
  if ((written <= 0) || (static_cast<std::size_t>(written) >= capacity)) {
    return false;
  }
  for (std::size_t i = 0U; out[i] != '\0'; ++i) {
    if (out[i] == '\\') {
      out[i] = '/';
    }
  }
  return true;
}

} // namespace

void set_editor_asset_service(EngineAssetDatabaseService *service) noexcept {
  g_editorAssetService = service;
}

void set_editor_mesh_registry(
    const renderer::GpuMeshRegistry *registry) noexcept {
  g_editorMeshRegistry = registry;
}

bool editor_mesh_local_bounds(std::uint64_t meshAssetId, math::Vec3 *outCenter,
                              math::Vec3 *outHalfExtents) noexcept {
  if ((outCenter == nullptr) || (outHalfExtents == nullptr) ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->database == nullptr) ||
      (g_editorMeshRegistry == nullptr)) {
    return false;
  }
  // Peeked, as render prep culls: reading bounds is not a use of the mesh.
  const renderer::MeshHandle handle =
      renderer::peek_mesh_asset(g_editorAssetService->database, meshAssetId);
  const renderer::GpuMesh *mesh =
      (handle != renderer::kInvalidMeshHandle)
          ? renderer::lookup_gpu_mesh(g_editorMeshRegistry, handle)
          : nullptr;
  if (mesh == nullptr) {
    return false;
  }
  *outCenter = mesh->boundsCenter;
  *outHalfExtents = mesh->boundsHalfExtents;
  return true;
}

std::uint64_t editor_request_mesh_asset(const char *virtualPath) noexcept {
  if ((virtualPath == nullptr) || (virtualPath[0] == '\0') ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->database == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return content::kInvalidAssetId;
  }

  const content::AssetId assetId =
      content::asset_id_for_path(g_editorAssetService->catalog, virtualPath);
  if (assetId == content::kInvalidAssetId) {
    return content::kInvalidAssetId;
  }
  // A mesh the editor names by path is catalogued under that path. The
  // identity stays whatever the mount walk already recorded for it: this
  // path is a load, not an import, so it never mints one.
  static_cast<void>(note_mesh_asset_path(g_editorAssetService->catalog, assetId,
                                         virtualPath, core::AssetRef{}));

  const content::AssetState state =
      renderer::mesh_asset_state(g_editorAssetService->database, assetId);
  if (state == content::AssetState::Ready) {
    return assetId;
  }

  char osPath[512] = {};
  if (!core::vfs_resolve_os_path(virtualPath, osPath, sizeof(osPath))) {
    core::log_message(core::LogLevel::Error, "editor",
                      "editor_request_mesh_asset: virtual path did not "
                      "resolve to an OS path");
    return content::kInvalidAssetId;
  }

  if (!renderer::request_mesh_asset_streaming_load(
          g_editorAssetService->database, assetId, osPath)) {
    core::log_message(core::LogLevel::Error, "editor",
                      "editor_request_mesh_asset: streaming request rejected");
    return content::kInvalidAssetId;
  }

  if (g_editorAssetService->streamingQueue != nullptr) {
    const content::LoadHandle handle = content::load_asset_async(
        g_editorAssetService->streamingQueue, assetId, osPath,
        content::LoadPriority::High);
    if (!handle.valid()) {
      static_cast<void>(renderer::set_mesh_asset_state(
          g_editorAssetService->database, assetId, content::AssetState::Failed,
          renderer::kInvalidMeshHandle));
      core::log_message(core::LogLevel::Error, "editor",
                        "editor_request_mesh_asset: async load enqueue failed");
      return content::kInvalidAssetId;
    }
  }

  return assetId;
}

std::size_t editor_query_assets(content::AssetTypeTag typeTag,
                                const char *query,
                                EditorAssetSearchResult *outResults,
                                std::size_t maxResults,
                                std::size_t *outMatchCount) noexcept {
  if (outMatchCount != nullptr) {
    *outMatchCount = 0U;
  }
  if ((outResults == nullptr) || (maxResults == 0U) ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return 0U;
  }

  const content::AssetCatalog *catalog = g_editorAssetService->catalog;
  const std::size_t wanted = (maxResults < kMaxEditorAssetSearchResults)
                                 ? maxResults
                                 : kMaxEditorAssetSearchResults;
  content::AssetId ids[kMaxEditorAssetSearchResults] = {};
  const std::size_t matches =
      content::find_assets_of_type(catalog, typeTag, query, ids, wanted);
  if (outMatchCount != nullptr) {
    *outMatchCount = matches;
  }

  const std::size_t found = (matches < wanted) ? matches : wanted;
  std::size_t written = 0U;
  for (std::size_t i = 0U; i < found; ++i) {
    const content::AssetMetadata *metadata =
        content::find_asset_metadata(catalog, ids[i]);
    if (metadata == nullptr) {
      continue;
    }
    EditorAssetSearchResult &result = outResults[written];
    result.assetId = ids[i];
    std::snprintf(result.path, sizeof(result.path), "%s",
                  metadata->filePath.data());
    ++written;
  }
  return written;
}

bool editor_asset_display_path(std::uint64_t assetId, char *outPath,
                               std::size_t outPathSize) noexcept {
  if ((outPath == nullptr) || (outPathSize == 0U) ||
      (assetId == content::kInvalidAssetId) ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return false;
  }
  const content::AssetMetadata *metadata =
      content::find_asset_metadata(g_editorAssetService->catalog, assetId);
  if (metadata == nullptr) {
    return false;
  }
  std::snprintf(outPath, outPathSize, "%s", metadata->filePath.data());
  return true;
}

core::AssetRef editor_asset_ref(std::uint64_t assetId) noexcept {
  if ((assetId == content::kInvalidAssetId) ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return core::AssetRef{};
  }
  const content::AssetMetadata *metadata =
      content::find_asset_metadata(g_editorAssetService->catalog, assetId);
  // A record without an identity is reported by the mount walk, not
  // invented here: the reference stays nil so the gesture cannot write a
  // made-up identity into a document.
  return (metadata != nullptr) ? metadata->ref : core::AssetRef{};
}

std::uint64_t editor_asset_id_for_path(const char *virtualPath) noexcept {
  return content::asset_id_for_path((g_editorAssetService != nullptr)
                                        ? g_editorAssetService->catalog
                                        : nullptr,
                                    virtualPath);
}

bool editor_moved_asset_path(const AssetMove &move, const char *virtualPath,
                             char *out, std::size_t outSize) noexcept {
  return (g_editorAssetService != nullptr) &&
         (g_editorAssetService->catalog != nullptr) &&
         moved_asset_path(*g_editorAssetService->catalog, move, virtualPath,
                          out, outSize);
}

std::size_t editor_moved_asset_referrers(const AssetMove &move, char *outPaths,
                                         std::size_t pathSize,
                                         std::size_t maxPaths) noexcept {
  if ((g_editorAssetService == nullptr) ||
      (g_editorAssetService->catalog == nullptr) || (outPaths == nullptr)) {
    return 0U;
  }
  const content::AssetCatalog &catalog = *g_editorAssetService->catalog;
  std::unique_ptr<content::AssetId[]> ids(
      new (std::nothrow) content::AssetId[maxPaths + 1U]);
  if (ids == nullptr) {
    return maxPaths + 1U; // reads as too many, which the caller refuses
  }
  const std::size_t count =
      find_moved_asset_referrers(catalog, move, ids.get(), maxPaths);
  for (std::size_t i = 0U; i < std::min(count, maxPaths); ++i) {
    const content::AssetMetadata *document =
        content::find_asset_metadata(&catalog, ids[i]);
    const int written = std::snprintf(
        outPaths + (i * pathSize), pathSize, "%s",
        (document != nullptr) ? document->filePath.data() : "");
    if ((written <= 0) || (static_cast<std::size_t>(written) >= pathSize)) {
      return maxPaths + 1U; // a path that does not fit cannot be rewritten
    }
  }
  return count;
}

AssetRelocationReport
editor_relocate_moved_assets(const AssetMove &move) noexcept {
  if (g_editorAssetService == nullptr) {
    return AssetRelocationReport{};
  }
  return relocate_moved_assets(g_editorAssetService->catalog,
                               g_editorAssetService->database, move);
}

std::uint64_t editor_asset_id(const core::AssetRef &ref) noexcept {
  if (!core::asset_ref_is_valid(ref) || (g_editorAssetService == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return content::kInvalidAssetId;
  }
  const content::AssetMetadata *metadata =
      content::find_asset_metadata_by_ref(g_editorAssetService->catalog, ref);
  return (metadata != nullptr) ? metadata->assetId : content::kInvalidAssetId;
}

bool editor_source_contents(const char *sourceOsPath,
                            content::SourceContents *out) noexcept {
  return content::read_source_contents_of(
      (g_editorAssetService != nullptr) ? g_editorAssetService->catalog
                                        : nullptr,
      sourceOsPath, out);
}

bool editor_primary_output_os_path(const char *sourceOsPath, char *out,
                                   std::size_t size) noexcept {
  return content::find_primary_output_os_path(
      (g_editorAssetService != nullptr) ? g_editorAssetService->catalog
                                        : nullptr,
      sourceOsPath, out, size);
}

bool editor_retag_asset(const char *virtualPath,
                        const content::AssetLabels &before,
                        const content::AssetLabels &after) noexcept {
  if ((virtualPath == nullptr) || (g_editorAssetService == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return false;
  }
  content::AssetCatalog *catalog = g_editorAssetService->catalog;
  const content::AssetId id = content::asset_id_for_path(catalog, virtualPath);
  if (content::find_asset_metadata(catalog, id) == nullptr) {
    return false;
  }
  for (std::size_t i = 0U; i < before.count; ++i) {
    if (!content::asset_labels_has(after, before.names[i].data())) {
      static_cast<void>(
          content::remove_asset_tag(catalog, id, before.names[i].data()));
    }
  }
  for (std::size_t i = 0U; i < after.count; ++i) {
    static_cast<void>(
        content::add_asset_tag(catalog, id, after.names[i].data()));
  }
  return true;
}

namespace {

/// Builds the state struct from an already-registered material id; false
/// (state left default) when the id is not (or no longer) Ready.
bool fill_material_state(content::AssetId materialId,
                         EditorMaterialState *outState) noexcept {
  const renderer::Material *params = renderer::find_material_params(
      g_editorAssetService->database, materialId);
  if (params == nullptr) {
    return false;
  }

  outState->found = true;
  outState->materialId = materialId;
  outState->params = *params;
  const renderer::MaterialTextureSlots *slots =
      renderer::find_material_texture_slots(g_editorAssetService->database,
                                            materialId);
  if (slots != nullptr) {
    outState->textureSlots = *slots;
  }
  if (const renderer::MaterialParameterValues *values =
          renderer::find_material_parameter_values(
              g_editorAssetService->database, materialId);
      values != nullptr) {
    outState->parameters = *values;
  }
  outState->hasParent = renderer::find_material_parent_virtual_path(
      g_editorAssetService->catalog, materialId, outState->parentVirtualPath,
      sizeof(outState->parentVirtualPath));
  if (outState->hasParent) {
    static_cast<void>(renderer::resolve_material_parameter_values(
        g_editorAssetService->database, g_editorAssetService->catalog,
        renderer::find_material_parent_id(g_editorAssetService->catalog,
                                          materialId),
        &outState->inheritedParameters));
  }
  return true;
}

} // namespace

EditorMaterialState editor_load_material(const char *virtualPath) noexcept {
  EditorMaterialState state{};
  if ((virtualPath == nullptr) || (virtualPath[0] == '\0') ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->database == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return state;
  }

  const auto loadResult =
      renderer::load_material_asset(g_editorAssetService->database,
                                    g_editorAssetService->catalog, virtualPath);
  if (!loadResult.has_value()) {
    return state;
  }

  static_cast<void>(fill_material_state(*loadResult, &state));
  return state;
}

EditorMaterialState
editor_loaded_material(content::AssetId materialId) noexcept {
  EditorMaterialState state{};
  if ((materialId != content::kInvalidAssetId) &&
      (g_editorAssetService != nullptr) &&
      (g_editorAssetService->database != nullptr) &&
      (g_editorAssetService->catalog != nullptr)) {
    static_cast<void>(fill_material_state(materialId, &state));
  }
  return state;
}

bool editor_set_material_params(
    content::AssetId materialId, const renderer::Material &params,
    const renderer::MaterialTextureSlots &textureSlots) noexcept {
  if ((materialId == content::kInvalidAssetId) ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->database == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return false;
  }

  return renderer::edit_material_asset(g_editorAssetService->database,
                                       g_editorAssetService->catalog,
                                       materialId, params, textureSlots);
}

const renderer::ProgramParameterLayout *
editor_program_parameters(std::uint8_t programId) noexcept {
  if (programId >= renderer::kMaxParameterPrograms) {
    return nullptr;
  }
  return &renderer::program_parameter_store().layouts[programId];
}

bool editor_set_material_parameters(
    content::AssetId materialId,
    const renderer::MaterialParameterValues &values) noexcept {
  if ((g_editorAssetService == nullptr) ||
      (g_editorAssetService->database == nullptr) ||
      (renderer::find_material_params(g_editorAssetService->database,
                                      materialId) == nullptr)) {
    return false;
  }
  return renderer::set_material_parameter_values(g_editorAssetService->database,
                                                 materialId, values);
}

std::uint16_t editor_material_overrides(content::AssetId materialId) noexcept {
  if ((g_editorAssetService == nullptr) ||
      (g_editorAssetService->database == nullptr)) {
    return renderer::material_field::kAll;
  }
  return renderer::material_overrides(g_editorAssetService->database,
                                      materialId);
}

bool editor_restore_material(content::AssetId materialId,
                             const renderer::Material &params,
                             const renderer::MaterialTextureSlots &textureSlots,
                             std::uint16_t overrides) noexcept {
  if ((materialId == content::kInvalidAssetId) ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->database == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return false;
  }
  return renderer::restore_material_asset(
      g_editorAssetService->database, g_editorAssetService->catalog, materialId,
      params, textureSlots, overrides);
}

bool editor_save_material(const char *virtualPath,
                          const char *parentVirtualPath) noexcept {
  if ((virtualPath == nullptr) || (virtualPath[0] == '\0') ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->database == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return false;
  }

  const content::AssetId materialId =
      content::asset_id_for_path(g_editorAssetService->catalog, virtualPath);
  const renderer::Material *params =
      renderer::find_material_params(g_editorAssetService->database, materialId);
  if (params == nullptr) {
    return false;
  }
  const renderer::MaterialTextureSlots *slots =
      renderer::find_material_texture_slots(g_editorAssetService->database,
                                            materialId);
  const renderer::MaterialTextureSlots emptySlots{};
  // Never null: a material that authors no values writes none, rather than
  // carrying the ones its file held before the author removed them.
  const renderer::MaterialParameterValues noValues{};
  const renderer::MaterialParameterValues *values =
      renderer::find_material_parameter_values(g_editorAssetService->database,
                                               materialId);
  const bool saved = renderer::save_material_asset(
      g_editorAssetService->catalog, virtualPath, *params,
      (slots != nullptr) ? *slots : emptySlots,
      {parentVirtualPath, renderer::material_overrides(
                              g_editorAssetService->database, materialId)},
      (values != nullptr) ? values : &noValues);
  if (saved) {
    // The catalog's record of what the material references follows the
    // file the author just wrote.
    static_cast<void>(content::index_document_references(
        g_editorAssetService->catalog, materialId));
  }
  return saved;
}

bool editor_create_material(const char *virtualPath) noexcept {
  if ((virtualPath == nullptr) || (virtualPath[0] == '\0') ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return false;
  }
  return renderer::save_material_asset(
      g_editorAssetService->catalog, virtualPath, renderer::Material{},
      renderer::MaterialTextureSlots{}, renderer::MaterialParent{});
}

EditorMaterialState editor_reload_material(const char *virtualPath) noexcept {
  EditorMaterialState state{};
  if ((virtualPath == nullptr) || (virtualPath[0] == '\0') ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->database == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return state;
  }

  const auto reloadResult = renderer::reload_material_asset(
      g_editorAssetService->database, g_editorAssetService->catalog,
      virtualPath);
  if (!reloadResult.has_value()) {
    return state;
  }

  static_cast<void>(fill_material_state(*reloadResult, &state));
  return state;
}

EditorIdentityResult
editor_establish_asset_identity(const char *osPath) noexcept {
  if ((osPath == nullptr) || (osPath[0] == '\0')) {
    return EditorIdentityResult::WriteFailed;
  }

  content::AssetSidecar existing{};
  switch (content::read_asset_sidecar(osPath, &existing)) {
  case content::SidecarReadResult::Ok:
    return EditorIdentityResult::AlreadyIdentified;
  case content::SidecarReadResult::Unreadable:
  case content::SidecarReadResult::Malformed:
    core::log_path_diagnostic(
        core::LogLevel::Error, "editor", osPath,
        "a sidecar is already there and will not read; repair or delete it "
        "rather than letting a save mint a second identity for this asset");
    return EditorIdentityResult::SidecarUnusable;
  case content::SidecarReadResult::Absent:
    break;
  }

  content::AssetSidecar sidecar{};
  sidecar.guid = content::generate_asset_guid();
  if (!content::asset_guid_is_valid(sidecar.guid)) {
    return EditorIdentityResult::WriteFailed;
  }
  if (!content::write_asset_sidecar(osPath, sidecar)) {
    core::log_path_diagnostic(core::LogLevel::Error, "editor", osPath,
                              "the asset's sidecar could not be written, so "
                              "it would have no identity to be referenced by");
    return EditorIdentityResult::WriteFailed;
  }

  // Catalogue it under the identity just minted. Without this the asset
  // is referenceable only after a restart re-walks the mount, which for
  // something the author just created reads as the save having failed.
  char virtualPath[520] = {};
  if ((g_editorAssetService != nullptr) &&
      (g_editorAssetService->catalog != nullptr) &&
      catalog_virtual_path(osPath, virtualPath, sizeof(virtualPath))) {
    content::AssetMetadata metadata{};
    metadata.assetId =
        content::asset_id_for_path(g_editorAssetService->catalog, virtualPath);
    metadata.typeTag = content::classify_asset_path(virtualPath).tag;
    metadata.ref = content::asset_ref_primary(sidecar.guid);
    content::write_metadata_path(&metadata.filePath, virtualPath);
    static_cast<void>(content::register_asset_metadata(
        g_editorAssetService->catalog, metadata));
  }
  return EditorIdentityResult::Created;
}

void editor_index_document_references(const char *osPath) noexcept {
  char virtualPath[520] = {};
  if ((osPath == nullptr) || (osPath[0] == '\0') ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->catalog == nullptr) ||
      !catalog_virtual_path(osPath, virtualPath, sizeof(virtualPath))) {
    return;
  }
  static_cast<void>(content::index_document_references(
      g_editorAssetService->catalog,
      content::asset_id_for_path(g_editorAssetService->catalog, virtualPath)));
}

bool editor_catalog_cook(const char *outputOsPath, AssetMovedCallback moved,
                         void *userData) noexcept {
  if ((outputOsPath == nullptr) || (outputOsPath[0] == '\0') ||
      (g_editorAssetService == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return false;
  }
  // The cook writes its stamp beside its primary output, last.
  char stamp[640] = {};
  const int written = std::snprintf(stamp, sizeof(stamp), "%s%s", outputOsPath,
                                    content::kCookStampSuffix);
  if ((written <= 0) || (static_cast<std::size_t>(written) >= sizeof(stamp))) {
    core::log_path_diagnostic(core::LogLevel::Warning, "assets", outputOsPath,
                              "the cook stamp's path is too long to read; "
                              "what the cook made is catalogued only when "
                              "the project is next opened");
    return false;
  }
  return take_in_cook(g_editorAssetService->catalog,
                      g_editorAssetService->database, active_config(), stamp,
                      moved, userData);
}

AssetRefreshReport editor_refresh_assets(AssetMovedCallback moved,
                                         void *userData) noexcept {
  if (g_editorAssetService == nullptr) {
    return AssetRefreshReport{};
  }
  return refresh_project_assets(g_editorAssetService->catalog,
                                g_editorAssetService->database, active_config(),
                                moved, userData);
}

std::vector<content::MissingAsset>
editor_missing_assets(const core::AssetGuid *source) {
  if ((g_editorAssetService == nullptr) ||
      (g_editorAssetService->catalog == nullptr)) {
    return {};
  }
  return content::find_missing_assets(*g_editorAssetService->catalog,
                                      active_config().assetMount, source);
}

} // namespace engine::runtime

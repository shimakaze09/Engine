// Implements the mesh reference resolution pass: for every mesh id the
// World references and the asset database holds Unloaded, the catalog's
// path is resolved through the mount and handed to the streaming queue at
// normal priority. Enqueue failure puts the record back to Unloaded so the
// next frame retries instead of leaving a Loading record nobody serves.

#include "mesh_reference_resolution.h"

#include <cstdio>
#include <cstring>

#include "engine/content/asset_identity.h"
#include "engine/content/asset_streaming.h"
#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/runtime/world.h"

namespace engine {
namespace {

constexpr const char *kChannel = "assets";

/// True when `id` was already reported for this content.
bool already_reported(const UnresolvedMeshReports &reports,
                      content::AssetId id) noexcept {
  for (std::size_t i = 0U; i < reports.count; ++i) {
    if (reports.ids[i] == id) {
      return true;
    }
  }
  return false;
}

/// Logs one record for an id the catalog cannot place, the first time the
/// id is met for this content; the table full is itself said once.
void report_unresolved(UnresolvedMeshReports *reports, content::AssetId id,
                       runtime::PersistentId entityId, const char *path,
                       const char *reason) noexcept {
  if (already_reported(*reports, id)) {
    return;
  }
  if (reports->count >= UnresolvedMeshReports::kMaxReported) {
    if (!reports->overflowReported) {
      reports->overflowReported = true;
      core::log_message(core::LogLevel::Warning, kChannel,
                        "mesh references: more ids than the report table "
                        "holds are unplaceable; later ones are not listed");
    }
    return;
  }
  reports->ids[reports->count] = id;
  ++reports->count;

  char message[192] = {};
  std::snprintf(message, sizeof(message),
                "mesh reference 0x%016llX %s; the entity draws nothing",
                static_cast<unsigned long long>(id), reason);
  core::Diagnostic record =
      core::make_diagnostic(core::LogLevel::Warning, kChannel, message);
  record.assetId = id;
  record.entityPersistentId = entityId;
  if (path != nullptr) {
    core::diagnostic_set_path(&record, path);
  }
  core::log_diagnostic(record);
}

/// True when `ref` was already reported for this content.
bool ref_already_reported(const UnresolvedMeshReports &reports,
                          const core::AssetRef &ref) noexcept {
  for (std::size_t i = 0U; i < reports.refCount; ++i) {
    if (reports.refs[i] == ref) {
      return true;
    }
  }
  return false;
}

/// Reports a reference the catalog cannot place. Named by its canonical
/// text rather than by an id, because the whole point of the failure is
/// that no id was found for it, and by what the reference was for, so a
/// material that failed to place does not send a reader looking at
/// meshes.
void report_unbound(UnresolvedMeshReports *reports, const char *kind,
                    const core::AssetRef &ref,
                    runtime::PersistentId entityId) noexcept {
  if (ref_already_reported(*reports, ref)) {
    return;
  }
  if (reports->refCount >= UnresolvedMeshReports::kMaxReported) {
    if (!reports->overflowReported) {
      reports->overflowReported = true;
      core::log_message(core::LogLevel::Warning, kChannel,
                        "mesh references: more unplaceable references than "
                        "the report table holds; later ones are not listed");
    }
    return;
  }
  reports->refs[reports->refCount] = ref;
  ++reports->refCount;

  char refText[content::kAssetRefTextLength + 1U] = {};
  static_cast<void>(content::format_asset_ref(ref, refText, sizeof(refText)));
  char message[256] = {};
  std::snprintf(message, sizeof(message),
                "%s reference %s names no catalogued asset, so the entity "
                "draws nothing; the asset is missing from the project or was "
                "never imported",
                kind, refText);
  core::Diagnostic record =
      core::make_diagnostic(core::LogLevel::Warning, kChannel, message);
  record.entityPersistentId = entityId;
  core::log_diagnostic(record);
}

/// Binds one authored reference to the id the catalog gives it, writing
/// the answer into `*outId`. A nil reference binds nothing and is not a
/// failure: a mesh may legitimately name no asset.
///
/// A slot that already holds an id is left alone, so the catalog lookup —
/// a scan of the metadata table — happens once per reference and not once
/// per reference per frame. Only a reference the catalog could not place
/// is retried, because an import can give it an asset later.
void bind_reference(const runtime::EngineAssetDatabaseService *service,
                    UnresolvedMeshReports *reports, const char *kind,
                    const core::AssetRef &ref, runtime::PersistentId entityId,
                    MeshResolutionPass *pass,
                    content::AssetId *outId) noexcept {
  if (!core::asset_ref_is_valid(ref) || (*outId != content::kInvalidAssetId)) {
    return;
  }
  const content::AssetMetadata *metadata =
      content::find_asset_metadata_by_ref(service->catalog, ref);
  if ((metadata == nullptr) ||
      (metadata->assetId == content::kInvalidAssetId)) {
    ++pass->unbound;
    report_unbound(reports, kind, ref, entityId);
    return;
  }
  *outId = metadata->assetId;
  ++pass->bound;
}

/// One bound id: places it, requests it, or reports it.
void resolve_reference(runtime::EngineAssetDatabaseService *service,
                       UnresolvedMeshReports *reports, content::AssetId id,
                       runtime::PersistentId entityId,
                       MeshResolutionPass *pass) noexcept {
  if (id == content::kInvalidAssetId) {
    return;
  }
  renderer::AssetDatabase *database = service->database;
  if (renderer::mesh_asset_state(database, id) !=
      content::AssetState::Unloaded) {
    return;
  }

  const content::AssetMetadata *metadata =
      content::find_asset_metadata(service->catalog, id);
  if ((metadata == nullptr) ||
      (metadata->typeTag != content::AssetTypeTag::Mesh) ||
      (metadata->filePath[0] == '\0')) {
    ++pass->unresolved;
    report_unresolved(reports, id, entityId, nullptr,
                      "names no catalogued mesh");
    return;
  }

  char osPath[512] = {};
  if (!core::vfs_resolve_os_path(metadata->filePath.data(), osPath,
                                 sizeof(osPath))) {
    ++pass->unresolved;
    report_unresolved(reports, id, entityId, metadata->filePath.data(),
                      "is catalogued under a prefix that is not mounted");
    return;
  }

  if (!renderer::request_mesh_asset_streaming_load(database, id, osPath)) {
    ++pass->unresolved;
    report_unresolved(reports, id, entityId, metadata->filePath.data(),
                      "cannot take a mesh record (the table is full)");
    return;
  }
  if (service->streamingQueue == nullptr) {
    // No queue means no worker: the record stays Loading for a caller
    // that serves it synchronously, as the bootstrap loader does.
    ++pass->requested;
    return;
  }
  const content::LoadHandle handle =
      content::load_asset_async(service->streamingQueue, id, osPath,
                                content::LoadPriority::Normal);
  if (!handle.valid()) {
    static_cast<void>(renderer::set_mesh_asset_state(
        database, id, content::AssetState::Unloaded,
        renderer::kInvalidMeshHandle));
    return;
  }
  ++pass->requested;
}

/// Binds each entity's material slot references to the ids they name this
/// session; a slot already bound keeps its id.
void bind_material_slots(runtime::World &world,
                         const runtime::EngineAssetDatabaseService *service,
                         UnresolvedMeshReports *reports,
                         MeshResolutionPass *pass) noexcept {
  world.for_each<runtime::MaterialSlotsComponent>(
      [&](runtime::Entity entity,
          const runtime::MaterialSlotsComponent &) noexcept {
        runtime::MaterialSlotsComponent *slots =
            world.get_material_slots_ptr(entity);
        const runtime::PersistentId entityId = world.persistent_id(entity);
        for (std::size_t i = 0U; (slots != nullptr) &&
                                 (i < runtime::MaterialSlotsComponent::kSlots);
             ++i) {
          bind_reference(service, reports, "material slot",
                         slots->materialRefs[i], entityId, pass,
                         &slots->materialAssetIds[i]);
        }
      });
}

} // namespace

bool note_mesh_asset_path(content::AssetCatalog *catalog, content::AssetId id,
                          const char *virtualPath,
                          const core::AssetRef &ref) noexcept {
  if ((catalog == nullptr) || (id == content::kInvalidAssetId) ||
      (virtualPath == nullptr) || (virtualPath[0] == '\0')) {
    return false;
  }
  content::AssetMetadata metadata{};
  if (std::strlen(virtualPath) >= metadata.filePath.size()) {
    // An identity that does not fit whole would name a different asset.
    return false;
  }
  metadata.assetId = id;
  metadata.typeTag = content::AssetTypeTag::Mesh;
  metadata.ref = ref;
  content::write_metadata_path(&metadata.filePath, virtualPath);
  return content::register_asset_metadata_if_absent(catalog, metadata) !=
         content::CatalogInsert::Refused;
}

MeshResolutionPass request_referenced_mesh_assets(
    runtime::World &world, runtime::EngineAssetDatabaseService *service,
    UnresolvedMeshReports *reports) noexcept {
  MeshResolutionPass pass{};
  if ((service == nullptr) || (service->database == nullptr) ||
      (service->catalog == nullptr) || (reports == nullptr)) {
    return pass;
  }
  const std::uint32_t epoch = world.content_epoch();
  if (reports->contentEpoch != epoch) {
    *reports = UnresolvedMeshReports{};
    reports->contentEpoch = epoch;
  }

  // Bind, then load, in one walk per component kind: the loads work from
  // ids, and for anything a document authored the id is whatever the
  // catalog answers for the reference.
  world.for_each<runtime::MeshComponent>(
      [&](runtime::Entity entity, const runtime::MeshComponent &) noexcept {
        runtime::MeshComponent *mesh = world.get_mesh_component_ptr(entity);
        if (mesh == nullptr) {
          return;
        }
        const runtime::PersistentId entityId = world.persistent_id(entity);
        bind_reference(service, reports, "mesh", mesh->meshRef, entityId,
                       &pass, &mesh->meshAssetId);
        bind_reference(service, reports, "material", mesh->materialRef,
                       entityId, &pass, &mesh->materialAssetId);
        resolve_reference(service, reports, mesh->meshAssetId, entityId,
                          &pass);
      });

  bind_material_slots(world, service, reports, &pass);

  const std::size_t patchCount =
      world.component_count<runtime::FoliagePatchComponent>();
  for (std::size_t i = 0U; i < patchCount; ++i) {
    const runtime::Entity patchEntity = world.foliage_patch_entity_at(i);
    runtime::FoliagePatchComponent *patch =
        world.get_foliage_patch_component_ptr(patchEntity);
    if (patch == nullptr) {
      continue;
    }
    const runtime::PersistentId entityId = world.persistent_id(patchEntity);
    for (std::size_t lod = 0U; lod < runtime::FoliagePatchComponent::kMaxLods;
         ++lod) {
      bind_reference(service, reports, "foliage mesh", patch->meshRefs[lod],
                     entityId, &pass, &patch->meshAssetIds[lod]);
      resolve_reference(service, reports, patch->meshAssetIds[lod], entityId,
                        &pass);
    }
  }
  return pass;
}

} // namespace engine

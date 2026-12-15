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
#include "engine/renderer/material_loader.h"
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

/// Records `id` as reported for this content; false when it already is,
/// or the table is full (said once), so nothing is to be logged.
bool claim_report(UnresolvedMeshReports *reports,
                  content::AssetId id) noexcept {
  if (already_reported(*reports, id)) {
    return false;
  }
  if (reports->count >= UnresolvedMeshReports::kMaxReported) {
    if (!reports->overflowReported) {
      reports->overflowReported = true;
      core::log_message(core::LogLevel::Warning, kChannel,
                        "mesh references: more ids than the report table "
                        "holds are unplaceable; later ones are not listed");
    }
    return false;
  }
  reports->ids[reports->count] = id;
  ++reports->count;
  return true;
}

/// Logs the record of `message` for `id`, met on `entityId`.
void log_unresolved(const char *message, content::AssetId id,
                    runtime::PersistentId entityId, const char *path) noexcept {
  core::Diagnostic record =
      core::make_diagnostic(core::LogLevel::Warning, kChannel, message);
  record.assetId = id;
  record.entityPersistentId = entityId;
  if (path != nullptr) {
    core::diagnostic_set_path(&record, path);
  }
  core::log_diagnostic(record);
}

/// Logs one record for a mesh id the catalog cannot place, the first time
/// the id is met for this content.
void report_unresolved(UnresolvedMeshReports *reports, content::AssetId id,
                       runtime::PersistentId entityId, const char *path,
                       const char *reason) noexcept {
  if (!claim_report(reports, id)) {
    return;
  }
  char message[192] = {};
  std::snprintf(message, sizeof(message),
                "mesh reference 0x%016llX %s; the entity draws nothing",
                static_cast<unsigned long long>(id), reason);
  log_unresolved(message, id, entityId, path);
}

/// Logs one record for a material id that does not load, the first time
/// the id is met for this content.
void report_unloaded_material(UnresolvedMeshReports *reports,
                              content::AssetId id,
                              runtime::PersistentId entityId, const char *path,
                              const char *reason) noexcept {
  if (!claim_report(reports, id)) {
    return;
  }
  char message[192] = {};
  std::snprintf(message, sizeof(message),
                "material reference 0x%016llX %s; the entity draws with its "
                "mesh's own colours",
                static_cast<unsigned long long>(id), reason);
  log_unresolved(message, id, entityId, path);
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

/// Loads the material `id` names from the catalog's path for it when it is
/// not loaded, wherever under the mount the file lives: the materials
/// folder the bootstrap loads is a convention, not the only place a
/// material is (a model's cooked materials sit beside it). A material is a
/// small document, so it loads here on the main thread, and the pipeline
/// resolves its textures after this pass. One that is not catalogued as a
/// material, or does not load, is reported once and not tried again for
/// this content.
void load_material(runtime::EngineAssetDatabaseService *service,
                   UnresolvedMeshReports *reports, content::AssetId id,
                   runtime::PersistentId entityId,
                   MeshResolutionPass *pass) noexcept {
  if ((id == content::kInvalidAssetId) ||
      (renderer::material_asset_state(service->database, id) !=
       content::AssetState::Unloaded) ||
      already_reported(*reports, id)) {
    return;
  }
  const content::AssetMetadata *metadata =
      content::find_asset_metadata(service->catalog, id);
  if ((metadata == nullptr) ||
      (metadata->typeTag != content::AssetTypeTag::Material) ||
      (metadata->filePath[0] == '\0')) {
    ++pass->unresolved;
    report_unloaded_material(reports, id, entityId, nullptr,
                             "names no catalogued material");
    return;
  }
  if (!renderer::load_material_asset(service->database, service->catalog,
                                     metadata->filePath.data())
           .has_value()) {
    ++pass->unresolved;
    report_unloaded_material(reports, id, entityId, metadata->filePath.data(),
                             "names a material that does not load");
    return;
  }
  ++pass->materialsLoaded;
}

/// Binds each entity's material slot references to the ids they name this
/// session, a slot already bound keeping its id, and loads each.
void bind_material_slots(runtime::World &world,
                         runtime::EngineAssetDatabaseService *service,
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
          load_material(service, reports, slots->materialAssetIds[i], entityId,
                        pass);
        }
      });
}

/// Binds each decal's material reference to the id it names this session
/// and loads it, as a mesh's material is.
void bind_decal_materials(runtime::World &world,
                          runtime::EngineAssetDatabaseService *service,
                          UnresolvedMeshReports *reports,
                          MeshResolutionPass *pass) noexcept {
  world.for_each<runtime::DecalComponent>(
      [&](runtime::Entity entity, const runtime::DecalComponent &) noexcept {
        runtime::DecalComponent *decal = world.get_decal_ptr(entity);
        if (decal == nullptr) {
          return;
        }
        const runtime::PersistentId entityId = world.persistent_id(entity);
        bind_reference(service, reports, "decal material", decal->materialRef,
                       entityId, pass, &decal->materialAssetId);
        load_material(service, reports, decal->materialAssetId, entityId, pass);
      });
}

/// Binds each scatter's mesh and material references and loads both, as
/// a mesh's are.
void bind_scatter_references(runtime::World &world,
                             runtime::EngineAssetDatabaseService *service,
                             UnresolvedMeshReports *reports,
                             MeshResolutionPass *pass) noexcept {
  world.for_each<runtime::MeshScatterComponent>(
      [&](runtime::Entity entity,
          const runtime::MeshScatterComponent &) noexcept {
        runtime::MeshScatterComponent *scatter =
            world.get_mesh_scatter_ptr(entity);
        if (scatter == nullptr) {
          return;
        }
        const runtime::PersistentId entityId = world.persistent_id(entity);
        bind_reference(service, reports, "scatter mesh", scatter->meshRef,
                       entityId, pass, &scatter->meshAssetId);
        bind_reference(service, reports, "scatter material",
                       scatter->materialRef, entityId, pass,
                       &scatter->materialAssetId);
        resolve_reference(service, reports, scatter->meshAssetId, entityId,
                          pass);
        load_material(service, reports, scatter->materialAssetId, entityId,
                      pass);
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
        load_material(service, reports, mesh->materialAssetId, entityId, &pass);
      });

  bind_material_slots(world, service, reports, &pass);
  bind_decal_materials(world, service, reports, &pass);
  bind_scatter_references(world, service, reports, &pass);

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

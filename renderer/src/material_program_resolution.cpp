// Gives each material that names an authored surface the shading program
// id its draws carry: the surface's path comes from the catalog, and the
// program behind it is the backend's to load, reached through the
// acquire callback so this asset-side pass never touches a device.

#include "engine/content/asset_catalog.h"
#include "engine/core/logging.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/material_loader.h"

#include <cstdio>

namespace engine::renderer {

namespace {

/// Asks acquireFn for `record`'s program; true when it claimed an id.
bool resolve_record_program(const content::AssetCatalog &catalog,
                            MaterialAssetRecord &record,
                            MaterialProgramAcquireFn acquireFn,
                            void *userData) noexcept {
  const content::AssetMetadata *surface =
      content::find_asset_metadata(&catalog, record.params.program);
  if (surface == nullptr) {
    return false;
  }
  const AcquiredProgram acquired =
      acquireFn(surface->assetId, surface->filePath.data(), userData);
  if (acquired.programId == 0U) {
    return false;
  }
  record.params.authoredProgram = acquired.programId;
  if (!acquired.loaded) {
    char message[640] = {};
    std::snprintf(message, sizeof(message),
                  "material '%s': its program '%s' did not load, so it "
                  "draws physically based until the surface cooks",
                  record.sourcePath.data(), surface->filePath.data());
    core::log_message(core::LogLevel::Warning, "renderer", message);
  }
  return true;
}

/// Whether record `i` is a Ready material naming a program, with an id
/// for it (`resolved`) or without one.
bool names_program(const AssetDatabase &database, std::size_t i,
                   bool resolved) noexcept {
  const MaterialAssetRecord &record = database.materialAssets[i];
  return database.materialOccupied[i] &&
         (record.state == content::AssetState::Ready) &&
         (record.params.program != content::kInvalidAssetId) &&
         ((record.params.authoredProgram != 0U) == resolved);
}

} // namespace

std::size_t recheck_material_programs(AssetDatabase *database,
                                      const content::AssetCatalog *catalog,
                                      MaterialProgramAcquireFn acquireFn,
                                      void *userData) noexcept {
  if ((database == nullptr) || (catalog == nullptr) || (acquireFn == nullptr)) {
    return 0U;
  }
  std::size_t loaded = 0U;
  for (std::size_t i = 0U; i < database->materialAssets.size(); ++i) {
    if (!names_program(*database, i, true)) {
      continue;
    }
    MaterialAssetRecord &record = database->materialAssets[i];
    const content::AssetMetadata *surface =
        content::find_asset_metadata(catalog, record.params.program);
    if (surface == nullptr) {
      continue;
    }
    const AcquiredProgram acquired =
        acquireFn(surface->assetId, surface->filePath.data(), userData);
    if (acquired.programId != 0U) {
      record.params.authoredProgram = acquired.programId;
    }
    if (acquired.loaded) {
      ++loaded;
    }
  }
  return loaded;
}

std::size_t resolve_material_programs(AssetDatabase *database,
                                      const content::AssetCatalog *catalog,
                                      MaterialProgramAcquireFn acquireFn,
                                      void *userData) noexcept {
  if ((database == nullptr) || (catalog == nullptr) || (acquireFn == nullptr)) {
    return 0U;
  }
  std::size_t resolved = 0U;
  for (std::size_t i = 0U; i < database->materialAssets.size(); ++i) {
    if (!names_program(*database, i, false)) {
      continue;
    }
    MaterialAssetRecord &record = database->materialAssets[i];
    if (resolve_record_program(*catalog, record, acquireFn, userData)) {
      ++resolved;
    }
  }
  return resolved;
}

} // namespace engine::renderer

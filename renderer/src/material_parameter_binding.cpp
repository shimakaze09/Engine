// Implements the binding of materials' authored parameter values to the
// renderer's parameter blocks (bind_material_parameters, declared in
// material_loader.h with the other per-frame material syncs).

#include "engine/renderer/material_loader.h"

#include <cstdio>
#include <cstring>

#include "engine/core/logging.h"
#include "engine/renderer/material_inheritance.h"

namespace engine::renderer {

namespace {

/// The type a value of `kind` must be declared as to be uploaded.
ProgramParameterType declared_type(AuthoredParameterKind kind) noexcept {
  switch (kind) {
  case AuthoredParameterKind::Vec2:
    return ProgramParameterType::Vec2;
  case AuthoredParameterKind::Vec3:
    return ProgramParameterType::Vec3;
  case AuthoredParameterKind::Vec4:
    return ProgramParameterType::Vec4;
  case AuthoredParameterKind::Texture:
    return ProgramParameterType::Texture;
  case AuthoredParameterKind::Float:
  case AuthoredParameterKind::Cleared:
  default:
    return ProgramParameterType::Float;
  }
}

/// Program `programId`'s declaration of `name`, or null.
const ProgramParameterDeclaration *
find_declaration(const ProgramParameterStore &store, std::uint8_t programId,
                 const char *name) noexcept {
  const ProgramParameterLayout &layout = store.layouts[programId];
  for (std::size_t i = 0U; i < layout.count; ++i) {
    if (std::strncmp(layout.parameters[i].name.data(), name,
                     kProgramParameterNameCapacity) == 0) {
      return &layout.parameters[i];
    }
  }
  return nullptr;
}

/// Logs that `record`'s value `name` is left out, and why.
void warn_unbound(const MaterialAssetRecord &record, const char *name,
                  const char *why) noexcept {
  char message[512] = {};
  std::snprintf(message, sizeof(message),
                "material '%.260s': parameter '%.31s' %s, so it is not "
                "uploaded",
                record.sourcePath.data(), name, why);
  core::log_message(core::LogLevel::Warning, "material", message);
}

/// Puts `values` into `block` through program `programId`'s declaration,
/// leaving out, with a Warning, each it does not declare as that type.
void fill_block(AssetDatabase *database, ProgramParameterStore &store,
                MaterialParametersHandle block, std::uint8_t programId,
                const MaterialAssetRecord &record,
                const MaterialParameterValues &values) noexcept {
  for (std::size_t i = 0U; i < values.count; ++i) {
    const AuthoredParameter &value = values.entries[i];
    const ProgramParameterDeclaration *declared =
        find_declaration(store, programId, value.name.data());
    if (declared == nullptr) {
      warn_unbound(record, value.name.data(), "is not declared by its program");
    } else if (declared->type != declared_type(value.kind)) {
      warn_unbound(record, value.name.data(),
                   "is declared by its program as another type");
    } else {
      // A texture not loaded yet binds as none; the texture resolve counts
      // its load as a change, so the material is bound again with it.
      static_cast<void>(set_material_parameter(
          store, block, value.name.data(), value.value,
          resolve_texture_asset(database, value.texture)));
    }
  }
}

/// Gives `record` a fresh block for what its parent chain authors, or
/// none when it authors nothing; true when it now holds one.
bool bind_record(AssetDatabase *database, const content::AssetCatalog *catalog,
                 ProgramParameterStore &store,
                 MaterialAssetRecord &record) noexcept {
  release_material_parameters(store, record.boundParameters);
  record.boundParameters = MaterialParametersHandle{};
  record.params.parameters = MaterialParametersHandle{};
  MaterialParameterValues values{};
  if (!resolve_material_parameter_values(database, catalog, record.id,
                                         &values) ||
      (values.count == 0U)) {
    return false;
  }
  const std::uint8_t programId = shading_program_id(record.params.shadingModel);
  const MaterialParametersHandle block =
      create_material_parameters(store, programId);
  if (block.value == 0U) {
    return false;
  }
  fill_block(database, store, block, programId, record, values);
  record.boundParameters = block;
  record.params.parameters = block;
  return true;
}

/// Whether `record`'s block no longer fits it: its program changed, or a
/// reload rewrote the handle its parameters carry.
bool binding_stale(const ProgramParameterStore &store,
                   const MaterialAssetRecord &record) noexcept {
  const MaterialParameters *block =
      material_parameters(store, record.boundParameters);
  return (block != nullptr) &&
         ((block->programId !=
           shading_program_id(record.params.shadingModel)) ||
          (record.params.parameters != record.boundParameters));
}

} // namespace

std::size_t bind_material_parameters(AssetDatabase *database,
                                     const content::AssetCatalog *catalog,
                                     ProgramParameterStore &store) noexcept {
  if ((database == nullptr) || (catalog == nullptr)) {
    return 0U;
  }
  const bool everything =
      (database->boundParametersGeneration !=
       database->materialParametersGeneration) ||
      (database->boundDeclarationGeneration != store.declarationGeneration);
  std::size_t bound = 0U;
  for (std::size_t i = 0U; i < database->materialAssets.size(); ++i) {
    MaterialAssetRecord &record = database->materialAssets[i];
    if (!database->materialOccupied[i] ||
        (record.state != content::AssetState::Ready) ||
        (!everything && !binding_stale(store, record))) {
      continue;
    }
    bound += bind_record(database, catalog, store, record) ? 1U : 0U;
  }
  database->boundParametersGeneration = database->materialParametersGeneration;
  database->boundDeclarationGeneration = store.declarationGeneration;
  return bound;
}

} // namespace engine::renderer

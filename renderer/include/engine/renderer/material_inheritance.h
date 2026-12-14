// Declares material parent-chain resolution over the asset database: which
// material a material inherits from, and how a change to one reaches every
// material that inherits from it.
//
// A material record holds fully resolved values, so render prep reads it
// flat. What keeps those values honest is the record's override mask
// (MaterialAssetRecord::overriddenFields): the fields it authors are its
// own, and every other field is re-taken from its parent whenever the
// parent changes, in memory, without re-reading any file.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/renderer/asset_database.h"
#include "engine/renderer/material.h"

namespace engine::renderer {

/// Maximum parent-chain depth; the loader refuses a deeper chain
/// (including a cycle).
inline constexpr std::size_t kMaxMaterialParentDepth = 8U;

/// material_field bits for every authored field where `next` differs from
/// `current`, exactly compared, expanded from ENGINE_MATERIAL_PARAM_FIELDS
/// and ENGINE_MATERIAL_TEXTURE_FIELDS so a field added to the tables is
/// compared here too. Zero when nothing differs.
std::uint16_t material_changed_fields(
    const Material &current, const MaterialTextureSlots &currentSlots,
    const Material &next, const MaterialTextureSlots &nextSlots) noexcept;

/// The material `materialId` inherits from: its one Material-tagged
/// dependency. kInvalidAssetId when it has none or is unknown.
content::AssetId find_material_parent_id(const content::AssetCatalog *catalog,
                                         content::AssetId materialId) noexcept;

/// The parameter values `materialId` resolves to through its parent chain
/// (material_parameter_values.h): each material's own over its parent's,
/// from the root down. False when the chain is deeper than a loaded one
/// can be (kMaxMaterialParentDepth, a cycle) or its values do not fit
/// kMaxProgramParameters; `out` then holds none. Allocates nothing.
bool resolve_material_parameter_values(const AssetDatabase *database,
                                       const content::AssetCatalog *catalog,
                                       content::AssetId materialId,
                                       MaterialParameterValues *out) noexcept;

/// Whether `target` is `from` or one of its ancestors: true when making
/// `from` the parent of `target` would close a cycle.
bool material_chain_contains(const content::AssetCatalog *catalog,
                             content::AssetId from,
                             content::AssetId target) noexcept;

/// Brings every loaded material that depends on `changedId` up to date,
/// through the catalog's edges (content::notify_asset_changed): one that
/// inherits from a changed material takes every field it does not override
/// from its parent's current values, directly or through other materials;
/// one that names a changed texture drops that slot's handle for
/// resolve_material_textures to fetch again. Each dependent is visited
/// once. Every material's parameter block is bound again
/// (bind_material_parameters), since a parent's values or a texture's
/// handle may have changed. Returns how many catalogued dependents the
/// change reached.
std::size_t
propagate_material_to_dependents(AssetDatabase *database,
                                 const content::AssetCatalog *catalog,
                                 content::AssetId changedId) noexcept;

/// Applies an editor edit to a loaded material: every field that differs
/// from the record becomes one this material authors, the record takes the
/// new values, and the change reaches the material's dependents. False when
/// the id is not a loaded material.
bool edit_material_asset(AssetDatabase *database,
                         content::AssetCatalog *catalog,
                         content::AssetId materialId, const Material &params,
                         const MaterialTextureSlots &textureSlots) noexcept;

/// Sets a loaded material to exactly this state, overrides included -- an
/// editor undo or redo, which must also restore which fields the material
/// authors -- and re-resolves its dependents. `params.authoredProgram` is
/// not taken: the record keeps the id its program is registered under
/// while the program stays, and a changed program has none until
/// resolve_material_programs finds it. The catalog's edges follow the
/// references the material authors. False when the id is not a loaded
/// material.
bool restore_material_asset(AssetDatabase *database,
                            content::AssetCatalog *catalog,
                            content::AssetId materialId, const Material &params,
                            const MaterialTextureSlots &textureSlots,
                            std::uint16_t overriddenFields) noexcept;

} // namespace engine::renderer

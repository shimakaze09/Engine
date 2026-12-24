// Declares what an entity's drawing components draw with: the material each
// names, and the mesh a foliage level of detail does. Render prep submits
// their draws with these, and the pipeline warm-up finds the kinds of draw a
// scene holds by them, so the two agree about every entity.

#pragma once

#include <cstdint>

#include "engine/content/asset_metadata.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/material.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// The material a mesh draws with: its referenced material asset when
/// that resolves, else the component's inline fields, with a referenced
/// scene capture standing in for the albedo texture. Any thread, while
/// nothing changes `world` or `database`; allocates nothing.
renderer::Material draw_material(const World &world,
                                 const renderer::AssetDatabase *database,
                                 const MeshComponent &mesh) noexcept;

/// The material of material slot `slot`: the entity's resolved material
/// for it in `slots`, else `base`, slot 0's. As draw_material.
renderer::Material slot_material(const renderer::AssetDatabase *database,
                                 const MaterialSlotsComponent *slots,
                                 std::uint32_t slot,
                                 const renderer::Material &base) noexcept;

/// The material a scatter's instances draw with: the one it references,
/// or the default material while it names none or that one is not loaded.
/// As draw_material.
renderer::Material
scatter_material(const renderer::AssetDatabase *database,
                 const MeshScatterComponent &scatter) noexcept;

/// The material of a foliage patch: its component's inline fields.
renderer::Material
foliage_material(const FoliagePatchComponent &foliage) noexcept;

/// The mesh asset level of detail `lod` of `foliage` draws, or the first
/// the patch names when that level names none; kInvalidAssetId when it names
/// no mesh at all.
content::AssetId foliage_mesh_asset(const FoliagePatchComponent &foliage,
                                    std::uint32_t lod) noexcept;

} // namespace engine::runtime

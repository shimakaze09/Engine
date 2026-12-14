// Declares JSON material asset saving for the Engine renderer system.
//
// Serializes a resolved Material plus its texture-slot references into the
// schema documented in material_loader.h and commits the result with staged
// atomic replacement (core::atomic_write_file): a write, flush, or rename
// failure leaves the previous file on disk completely untouched. Members it
// does not write, a newer build's, are carried from the file on disk
// verbatim. A tool with no catalog serializes a parentless material from
// its textures' identities through the same field writer.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/asset_identity.h"
#include "engine/core/json.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/material.h"
#include "engine/renderer/material_parameter_values.h"

namespace engine::renderer {

/// Finds the material's parent, if any: the one dependency (recorded by the
/// loader) whose own metadata is Material-tagged rather than Texture-tagged.
/// Returns false when the material has no parent or its id/metadata cannot
/// be resolved; outPath is left untouched in that case.
bool find_material_parent_virtual_path(const content::AssetCatalog *catalog,
                                       content::AssetId materialId,
                                       char *outPath,
                                       std::size_t outPathCapacity) noexcept;

/// The parent a saved material inherits from and what it overrides of it.
struct MaterialParent final {
  /// Null or empty for no parent.
  const char *virtualPath = nullptr;
  /// The fields (material_field bits, see material_overrides) a material
  /// with a parent authors; one without writes every field.
  std::uint16_t overriddenFields = material_field::kAll;
};

/// Serializes `params`/`textureSlots` as a material document, one field per
/// line, and writes it to the OS path behind `virtualPath` with staged
/// atomic replacement.
/// With no `parent` every field is written; with one, only the fields it
/// overrides, so the saved material stays an instance its parent's edits
/// still reach. The parent and each written texture are saved as the
/// persistent identity the catalog records for them; one with no identity
/// there fails the save outright (logged) rather than silently dropping
/// the reference. `parameters`, the values the material authors itself
/// (material_parameter_values.h), replace the document's "parameters",
/// written by name in byte order, a texture value as its identity; empty
/// removes them, and null carries the document's own verbatim, for a
/// caller that does not edit them. False on any failure; the destination
/// file is guaranteed untouched (atomic_write_file's contract) whenever
/// this returns false.
bool save_material_asset(
    const content::AssetCatalog *catalog, const char *virtualPath,
    const Material &params, const MaterialTextureSlots &textureSlots,
    const MaterialParent &parent,
    const MaterialParameterValues *parameters = nullptr) noexcept;

/// The persistent identity of each texture a material samples, by
/// MaterialTextureSlots member; a nil ref leaves that slot empty. The
/// slots on the mesh's second UV set are texture_uv bits, as
/// MaterialTextureSlots carries them.
struct MaterialTextureRefs final {
  core::AssetRef albedo{};
  core::AssetRef metallicRoughness{};
  core::AssetRef emissive{};
  core::AssetRef occlusion{};
  core::AssetRef opacity{};
  std::uint8_t secondUvSet = 0U;
};

/// Serializes a material with no parent and no parameters into `writer`
/// as the whole document, byte for byte what save_material_asset writes
/// for the same values: every field of `params`, one per line, then a
/// "textures" object naming each valid ref of `textures` (left out when
/// none is). For a writer with no catalog to resolve textures through,
/// such as the asset packer's glTF material cook; the caller checks
/// writer.ok() and commits writer.result() itself. `writer` must be
/// empty and use JsonLayout::Lines for the bytes to match. Cannot fail
/// otherwise; allocates as JsonWriter does.
void write_material_document(core::JsonWriter &writer, const Material &params,
                             const MaterialTextureRefs &textures) noexcept;

} // namespace engine::renderer

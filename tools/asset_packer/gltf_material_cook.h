// Declares the glTF material cook: under primitivesAsSections each glTF
// material a cooked mesh of sections uses becomes a material sub-asset
// beside it, as Unity's model importer makes a material of each of a
// model's materials, so the model prefab can name a material per section.

#pragma once

#include <string>
#include <vector>

#include <cgltf.h>

#include "cooked_documents.h"
#include "engine/renderer/material.h"
#include "engine/renderer/material_writer.h"
#include "model_prefab.h"

namespace engine::tools {

/// The engine material glTF `material` describes, by the glTF spec's
/// metallic-roughness model: base colour, metallic and roughness factors
/// (the spec's defaults when the material gives none), the emissive
/// factor times KHR_materials_emissive_strength, the alpha mode and
/// cutoff, the base colour's alpha as opacity only when the material
/// blends, unlit shading under KHR_materials_unlit, and the base colour
/// texture's KHR_texture_transform offset and scale as the UV offset and
/// tiling. Each texture slot names its image by the identity of the
/// image's .meta beside `inputPath`; an embedded image, or one without
/// a readable .meta, is named on stderr and its slot left empty, and a
/// texture on the second UV set is named, since a material samples the
/// first. The normal texture has no slot to fill.
void material_from_gltf(const cgltf_material &material, const char *inputPath,
                        renderer::Material *outParams,
                        renderer::MaterialTextureRefs *outTextures);

/// Cooks every glTF material that `primitives` use, in the order they
/// first appear, to "<base>.<material name>.mat" (a material with no name,
/// or one whose sanitized name another took, as "material<index>"),
/// into `documents`, which keeps a file its author changed, and appends
/// each to `outMaterials`. A primitive
/// with no material makes none, and a material whose name still collides
/// is named on stderr as not imported. Returns 0, or the packer's exit
/// code after naming on stderr a file that cannot be read or a material
/// that cannot be built.
int cook_gltf_materials(const cgltf_data &data, const char *inputPath,
                        const std::string &base,
                        const std::vector<CookedPrimitive> &primitives,
                        DocumentWriter *documents,
                        std::vector<CookedMaterial> *outMaterials);

} // namespace engine::tools

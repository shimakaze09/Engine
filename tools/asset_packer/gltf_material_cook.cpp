// Implements the glTF material cook declared in gltf_material_cook.h:
// each glTF material becomes the renderer's own material document,
// written by its material writer, with each texture named by the
// identity of the image's .meta, so the material is exactly what the
// editor would save.

#include "gltf_material_cook.h"

#include <cstdio>
#include <filesystem>
#include <unordered_set>

#include "anim_cook.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/json.h"

namespace engine::tools {
namespace {

/// Exit code for a material sub-asset that cannot be built or written.
constexpr int kMaterialCookFailed = 25;

/// The identity of the image `view` samples: the GUID of the .meta beside
/// it, or a nil ref (named on stderr by `material` and `slot`) when it is
/// embedded or has none. An empty view is a nil ref and says nothing.
core::AssetRef texture_ref(const cgltf_texture_view &view,
                           const cgltf_material &material, const char *slot,
                           const char *inputPath) {
  const char *name = (material.name != nullptr) ? material.name : "";
  if ((view.texture == nullptr) || (view.texture->image == nullptr)) {
    return core::AssetRef{};
  }
  if (view.texcoord > 1) {
    std::fprintf(stderr,
                 "warning: material '%s' %s texture samples TEXCOORD_%d; a "
                 "material samples one of the first two UV sets, so it "
                 "samples the first\n",
                 name, slot, static_cast<int>(view.texcoord));
  }
  const cgltf_image &image = *view.texture->image;
  if ((image.uri == nullptr) || (image.buffer_view != nullptr) ||
      (std::string(image.uri).rfind("data:", 0U) == 0U)) {
    std::fprintf(stderr,
                 "warning: material '%s' %s texture: an embedded image has no "
                 "identity to name; import it as a file beside the source\n",
                 name, slot);
    return core::AssetRef{};
  }
  std::string uri(image.uri);
  uri.resize(cgltf_decode_uri(uri.data()));
  const std::filesystem::path imagePath =
      std::filesystem::path(inputPath).parent_path() / uri;
  content::AssetSidecar sidecar{};
  if (content::read_asset_sidecar(imagePath.string().c_str(), &sidecar) !=
      content::SidecarReadResult::Ok) {
    std::fprintf(stderr,
                 "warning: material '%s' %s texture: %s has no readable "
                 ".meta, so it has no identity to name; import it "
                 "(asset_packer --init-meta)\n",
                 name, slot, imagePath.generic_string().c_str());
    return core::AssetRef{};
  }
  return core::asset_ref_primary(sidecar.guid);
}

/// The name a material's sub-asset takes, recorded in `usedNames`; false
/// when it collides with one another material took.
bool material_name(const cgltf_data &data, const cgltf_material &material,
                   std::unordered_set<std::string> *usedNames,
                   std::string *outName) {
  const auto index = static_cast<std::size_t>(&material - data.materials);
  const std::string fallback = "material" + std::to_string(index);
  const bool named = (material.name != nullptr) && (material.name[0] != '\0');
  return derive_unique_clip_name(named ? std::string(material.name) : fallback,
                                 index, usedNames, outName) ||
         derive_unique_clip_name(fallback, index, usedNames, outName);
}

/// Adds `material` to `documents` as the material document at `path`.
DocumentOutcome add_material_document(const cgltf_material &material,
                                      const char *inputPath,
                                      const std::string &path,
                                      DocumentWriter *documents) {
  renderer::Material params{};
  renderer::MaterialTextureRefs textures{};
  material_from_gltf(material, inputPath, &params, &textures);
  core::JsonWriter writer{core::JsonLayout::Lines};
  renderer::write_material_document(writer, params, textures);
  if (!writer.ok()) {
    std::fprintf(stderr, "error: the material %s cannot be built\n",
                 path.c_str());
    return DocumentOutcome::Failed;
  }
  return documents->add(path, writer.result(), writer.result_size(),
                        kMaterialCookFailed);
}

/// The reference to the asset of its own at `path`, for a material whose
/// place it has; nil, said on stderr, when its .meta cannot be read.
core::AssetRef own_material_ref(const std::string &path) {
  content::AssetSidecar sidecar{};
  if (content::read_asset_sidecar(path.c_str(), &sidecar) !=
      content::SidecarReadResult::Ok) {
    std::fprintf(stderr,
                 "warning: %s.meta cannot be read, so the sections the "
                 "material is for draw with slot 0's\n",
                 path.c_str());
    return core::AssetRef{};
  }
  return core::asset_ref_primary(sidecar.guid);
}

/// Whether `material` is among `cooked` already.
bool cooked_already(const std::vector<CookedMaterial> &cooked,
                    const cgltf_material *material) {
  for (const CookedMaterial &entry : cooked) {
    if (entry.material == material) {
      return true;
    }
  }
  return false;
}

/// The slots of `material` whose texture samples glTF's TEXCOORD_1, as
/// texture_uv bits, among those `textures` names: the second UV set a
/// baked occlusion or light map most often takes.
std::uint8_t second_uv_slots(const cgltf_material &material,
                             const renderer::MaterialTextureRefs &textures) {
  const cgltf_pbr_metallic_roughness &pbr = material.pbr_metallic_roughness;
  const struct {
    const cgltf_texture_view &view;
    const core::AssetRef &ref;
    std::uint8_t bit;
  } slots[] = {{pbr.base_color_texture, textures.albedo,
                renderer::texture_uv::kAlbedoTexture},
               {pbr.metallic_roughness_texture, textures.metallicRoughness,
                renderer::texture_uv::kMetallicRoughnessTexture},
               {material.emissive_texture, textures.emissive,
                renderer::texture_uv::kEmissiveTexture},
               {material.occlusion_texture, textures.occlusion,
                renderer::texture_uv::kOcclusionTexture}};
  std::uint8_t second = 0U;
  for (const auto &slot : slots) {
    if ((slot.view.texcoord == 1) && core::asset_ref_is_valid(slot.ref)) {
      second = static_cast<std::uint8_t>(second | slot.bit);
    }
  }
  return second;
}

} // namespace

void material_from_gltf(const cgltf_material &material, const char *inputPath,
                        renderer::Material *outParams,
                        renderer::MaterialTextureRefs *outTextures) {
  renderer::Material &params = *outParams;
  renderer::MaterialTextureRefs &textures = *outTextures;
  params = renderer::Material{};
  textures = renderer::MaterialTextureRefs{};
  // cgltf gives a material without pbrMetallicRoughness the spec's
  // defaults, so the factors are read either way.
  const cgltf_pbr_metallic_roughness &pbr = material.pbr_metallic_roughness;
  params.albedo = math::Vec3(pbr.base_color_factor[0], pbr.base_color_factor[1],
                             pbr.base_color_factor[2]);
  params.metallic = pbr.metallic_factor;
  params.roughness = pbr.roughness_factor;
  const float strength = material.has_emissive_strength
                             ? material.emissive_strength.emissive_strength
                             : 1.0F;
  params.emissive = math::Vec3(material.emissive_factor[0] * strength,
                               material.emissive_factor[1] * strength,
                               material.emissive_factor[2] * strength);
  if (material.alpha_mode == cgltf_alpha_mode_mask) {
    params.alphaMode = renderer::AlphaMode::Mask;
    params.alphaCutoff = material.alpha_cutoff;
  } else if (material.alpha_mode == cgltf_alpha_mode_blend) {
    params.alphaMode = renderer::AlphaMode::Blend;
    params.opacity = pbr.base_color_factor[3];
  }
  if (material.unlit) {
    params.shadingModel = renderer::ShadingModel::Unlit;
  }
  if (pbr.base_color_texture.has_transform) {
    const cgltf_texture_transform &transform = pbr.base_color_texture.transform;
    params.uvTiling = math::Vec2(transform.scale[0], transform.scale[1]);
    params.uvOffset = math::Vec2(transform.offset[0], transform.offset[1]);
  }
  textures.albedo =
      texture_ref(pbr.base_color_texture, material, "albedo", inputPath);
  textures.metallicRoughness = texture_ref(
      pbr.metallic_roughness_texture, material, "metallicRoughness", inputPath);
  textures.emissive =
      texture_ref(material.emissive_texture, material, "emissive", inputPath);
  textures.occlusion =
      texture_ref(material.occlusion_texture, material, "occlusion", inputPath);
  textures.secondUvSet = second_uv_slots(material, textures);
}

int cook_gltf_materials(const cgltf_data &data, const char *inputPath,
                        const std::string &base,
                        const std::vector<CookedPrimitive> &primitives,
                        DocumentWriter *documents,
                        std::vector<CookedMaterial> *outMaterials) {
  std::unordered_set<std::string> usedNames{};
  for (const CookedPrimitive &primitive : primitives) {
    const cgltf_material *material =
        data.meshes[primitive.mesh].primitives[primitive.primitive].material;
    if ((material == nullptr) || cooked_already(*outMaterials, material)) {
      continue;
    }
    std::string name{};
    if (!material_name(data, *material, &usedNames, &name)) {
      std::fprintf(stderr,
                   "warning: not imported: material %zu: its sub-asset name "
                   "\"%s\" is taken by another material, so its sections "
                   "draw with slot 0's\n",
                   static_cast<std::size_t>(material - data.materials),
                   name.c_str());
      continue;
    }
    CookedMaterial cooked{material, base + "." + name + ".mat", {}};
    const DocumentOutcome outcome =
        add_material_document(*material, inputPath, cooked.path, documents);
    if (outcome == DocumentOutcome::Failed) {
      return kMaterialCookFailed;
    }
    if (outcome == DocumentOutcome::Cooked) {
      std::printf("cooked material: %s\n", cooked.path.c_str());
    } else if (outcome == DocumentOutcome::Blocked) {
      cooked.ownRef = own_material_ref(cooked.path);
    }
    outMaterials->push_back(cooked);
  }
  return 0;
}

} // namespace engine::tools

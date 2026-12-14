// Verifies the packer's glTF material cook: a glTF material becomes the
// engine material its spec describes (factors, the spec's defaults, the
// emissive strength, the alpha modes, unlit shading and the base colour
// texture's transform), each texture named by the identity of its
// image's .meta, with an embedded image or one without a .meta left out,
// and a texture on TEXCOORD_1 sampling the second UV set; and the cook
// writes one material sub-asset per material its primitives
// use, in first-use order, a colliding name falling back to the
// material's index.

#include "gltf_material_cook.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <cgltf.h>

#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"

namespace {

using engine::renderer::AlphaMode;
using engine::renderer::Material;
using engine::renderer::MaterialTextureRefs;
using engine::renderer::ShadingModel;

constexpr const char *kGltfPath = "gltf_material_cook_test.gltf";
constexpr const char *kImagePath = "gltf_material_cook_albedo.png";
constexpr const char *kBareImagePath = "gltf_material_cook_bare.png";
constexpr const char *kGuidText = "7a1c2e3d-4b5f-4a6b-8c7d-9e0f1a2b3c4d";
constexpr const char *kOutputBase = "gltf_material_cook_out";

int g_failures = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// Four materials over three images (one with a .meta, one without, one
/// embedded), and one mesh whose primitives use materials 0, 1, 3 (named
/// as 0 is) and none.
constexpr const char *kGltf = R"({
  "asset": {"version": "2.0"},
  "accessors": [{"componentType": 5126, "count": 3, "type": "VEC3"}],
  "images": [{"uri": "gltf_material_cook_albedo.png"},
             {"uri": "gltf_material_cook_bare.png"},
             {"uri": "data:image/png;base64,AAAA"}],
  "textures": [{"source": 0}, {"source": 1}, {"source": 2}],
  "materials": [
    {"name": "Glass", "alphaMode": "BLEND",
     "emissiveFactor": [1, 0.5, 0], "emissiveTexture": {"index": 2},
     "extensions": {"KHR_materials_emissive_strength":
                        {"emissiveStrength": 4}},
     "pbrMetallicRoughness": {
       "baseColorFactor": [0.75, 0.875, 1, 0.5],
       "metallicFactor": 0, "roughnessFactor": 0.125,
       "baseColorTexture": {"index": 0, "extensions": {
         "KHR_texture_transform": {"offset": [0.25, 0.5],
                                   "scale": [2, 3]}}},
       "metallicRoughnessTexture": {"index": 1}}},
    {"name": "Leaf", "alphaMode": "MASK", "alphaCutoff": 0.25,
     "occlusionTexture": {"index": 0, "texCoord": 1},
     "extensions": {"KHR_materials_unlit": {}}},
    {"name": "Bare"},
    {"name": "Glass"}
  ],
  "meshes": [{"primitives": [
    {"attributes": {"POSITION": 0}, "material": 0},
    {"attributes": {"POSITION": 0}, "material": 1},
    {"attributes": {"POSITION": 0}, "material": 0},
    {"attributes": {"POSITION": 0}, "material": 3},
    {"attributes": {"POSITION": 0}}]}]
})";

bool write_text(const char *path, const std::string &text) {
  std::ofstream out(path, std::ios::binary);
  out << text;
  return out.good();
}

std::string read_text(const char *path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

bool vec3_is(const engine::math::Vec3 &v, float x, float y, float z) {
  return (v.x == x) && (v.y == y) && (v.z == z);
}

/// The images beside the source; only the first is imported, its .meta
/// carrying kGuidText.
bool write_images(engine::core::AssetGuid *outGuid) {
  engine::content::AssetSidecar sidecar{};
  if (!write_text(kImagePath, "png") || !write_text(kBareImagePath, "png") ||
      !engine::content::parse_asset_guid(kGuidText, &sidecar.guid) ||
      !engine::content::write_asset_sidecar(kImagePath, sidecar)) {
    return false;
  }
  *outGuid = sidecar.guid;
  return true;
}

/// EXPECTATION: each material's spec values and textures come through.
void check_materials(const cgltf_data &data,
                     const engine::core::AssetGuid &guid) {
  Material glass{};
  MaterialTextureRefs glassTextures{};
  engine::tools::material_from_gltf(data.materials[0], kGltfPath, &glass,
                                    &glassTextures);
  expect(vec3_is(glass.albedo, 0.75F, 0.875F, 1.0F) &&
             (glass.metallic == 0.0F) && (glass.roughness == 0.125F),
         "the base colour, metallic and roughness factors");
  expect((glass.alphaMode == AlphaMode::Blend) && (glass.opacity == 0.5F),
         "a blended material's alpha is its opacity");
  expect(vec3_is(glass.emissive, 4.0F, 2.0F, 0.0F),
         "the emissive factor times its strength");
  expect((glass.uvTiling.x == 2.0F) && (glass.uvTiling.y == 3.0F) &&
             (glass.uvOffset.x == 0.25F) && (glass.uvOffset.y == 0.5F),
         "the base colour texture's transform is the UV tiling and offset");
  expect(glassTextures.albedo == engine::core::asset_ref_primary(guid),
         "the albedo texture is named by its image's .meta");
  expect(!engine::core::asset_ref_is_valid(glassTextures.metallicRoughness) &&
             !engine::core::asset_ref_is_valid(glassTextures.emissive) &&
             !engine::core::asset_ref_is_valid(glassTextures.occlusion),
         "an image without a .meta, an embedded one and none are empty");

  Material leaf{};
  MaterialTextureRefs leafTextures{};
  engine::tools::material_from_gltf(data.materials[1], kGltfPath, &leaf,
                                    &leafTextures);
  expect((leaf.alphaMode == AlphaMode::Mask) && (leaf.alphaCutoff == 0.25F) &&
             (leaf.opacity == 1.0F),
         "a masked material keeps its cutoff and stays opaque");
  expect(leaf.shadingModel == ShadingModel::Unlit,
         "KHR_materials_unlit is unlit shading");
  expect(engine::core::asset_ref_is_valid(leafTextures.occlusion) &&
             (leafTextures.secondUvSet ==
              engine::renderer::texture_uv::kOcclusionTexture),
         "a texture on TEXCOORD_1 samples the second UV set");
  expect(glassTextures.secondUvSet == 0U,
         "a texture on TEXCOORD_0 samples the first");

  Material bare{};
  MaterialTextureRefs bareTextures{};
  engine::tools::material_from_gltf(data.materials[2], kGltfPath, &bare,
                                    &bareTextures);
  expect(vec3_is(bare.albedo, 1.0F, 1.0F, 1.0F) && (bare.metallic == 1.0F) &&
             (bare.roughness == 1.0F) &&
             (bare.alphaMode == AlphaMode::Opaque) &&
             (bare.shadingModel == ShadingModel::Pbr) &&
             vec3_is(bare.emissive, 0.0F, 0.0F, 0.0F),
         "a material with no factors takes the spec's defaults");
}

/// EXPECTATION: one sub-asset per material used, in first-use order, the
/// second "Glass" as its index.
void check_cook(const cgltf_data &data) {
  std::vector<engine::tools::CookedPrimitive> primitives{};
  primitives.reserve(5U);
  for (std::size_t p = 0U; p < 5U; ++p) {
    primitives.push_back(engine::tools::CookedPrimitive{0U, p, "x.mesh"});
  }
  std::vector<std::string> outputs{};
  std::vector<engine::tools::CookedMaterial> materials{};
  expect(engine::tools::cook_gltf_materials(data, kGltfPath, kOutputBase,
                                            primitives, &outputs,
                                            &materials) == 0,
         "the materials cook");
  const std::string base(kOutputBase);
  expect((materials.size() == 3U) &&
             (materials[0].material == &data.materials[0]) &&
             (materials[0].path == base + ".Glass.mat") &&
             (materials[1].material == &data.materials[1]) &&
             (materials[1].path == base + ".Leaf.mat") &&
             (materials[2].material == &data.materials[3]) &&
             (materials[2].path == base + ".material3.mat"),
         "each material used once, in first-use order, the colliding name "
         "as its index");
  expect(outputs == std::vector<std::string>{base + ".Glass.mat",
                                             base + ".Leaf.mat",
                                             base + ".material3.mat"},
         "every file is an output");
  const std::string glass = read_text((base + ".Glass.mat").c_str());
  expect((glass.find("\"alphaMode\": \"blend\"") != std::string::npos) &&
             (glass.find(kGuidText) != std::string::npos) &&
             (glass.find("uvSet") == std::string::npos),
         "the written document holds the material and its texture");
  const std::string leaf = read_text((base + ".Leaf.mat").c_str());
  expect((leaf.find("\"texture\": \"") != std::string::npos) &&
             (leaf.find("\"uvSet\": 1") != std::string::npos),
         "a slot on the second UV set is written with its set");
  for (const std::string &path : outputs) {
    static_cast<void>(std::remove(path.c_str()));
  }
}

} // namespace

/// Runs every check; nonzero when one fails.
int main() {
  engine::core::AssetGuid guid{};
  expect(write_images(&guid), "the images and the .meta write");
  cgltf_options options{};
  cgltf_data *data = nullptr;
  const bool parsed = (cgltf_parse(&options, kGltf, std::strlen(kGltf),
                                   &data) == cgltf_result_success) &&
                      (data != nullptr);
  expect(parsed, "the glTF parses");
  if (parsed) {
    check_materials(*data, guid);
    check_cook(*data);
  }
  cgltf_free(data);
  for (const std::string &path :
       {std::string(kImagePath), std::string(kImagePath) + ".meta",
        std::string(kBareImagePath)}) {
    static_cast<void>(std::remove(path.c_str()));
  }
  if (g_failures != 0) {
    std::fprintf(stderr, "gltf_material_cook: %d failure(s)\n", g_failures);
    return 1;
  }
  std::puts("gltf_material_cook: all checks passed");
  return 0;
}

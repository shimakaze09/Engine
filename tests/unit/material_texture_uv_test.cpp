// Verifies which UV set a material's texture slot samples (#1483): the
// object form {"texture": <ref>, "uvSet": 1} reads as the slot's texture
// on the second set, and a reference, or the object with "uvSet" 0 or
// left out, as one on the first; an object with another set, another
// member or no texture refuses the load. A child inherits a slot's set
// with the slot, and overriding the slot sets its own. A save writes the
// object form only for a slot on the second set, which loads back as it
// was; the packer's writer writes the same. An edit of only a slot's set
// is an edit of that slot, and the texture resolve hands each material's
// sets to the draw with its handles.

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>

#include "engine/content/asset_catalog.h"
#include "engine/core/json.h"
#include "engine/core/vfs.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/material_inheritance.h"
#include "engine/renderer/material_loader.h"
#include "engine/renderer/material_writer.h"

#include "../material_ref_fixture.h"

namespace {

using engine::content::AssetId;
using engine::renderer::AssetDatabase;
namespace uv = engine::renderer::texture_uv;

engine::content::AssetCatalog *g_catalog = nullptr;

constexpr const char *kTexturePath = "mat/material_texture_uv_ao.png";
constexpr const char *kParentOs = "material_texture_uv_parent.json";
constexpr const char *kChildOs = "material_texture_uv_child.json";
constexpr const char *kSavedOs = "material_texture_uv_saved.json";
constexpr const char *kParentPath = "mat/material_texture_uv_parent.json";
constexpr const char *kChildPath = "mat/material_texture_uv_child.json";
constexpr const char *kSavedPath = "mat/material_texture_uv_saved.json";

bool write_file(const char *path, const std::string &text) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t written = std::fwrite(text.data(), 1U, text.size(), file);
  std::fclose(file);
  return written == text.size();
}

std::string read_file(const char *path) noexcept {
  std::string text{};
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  if (file == nullptr) {
    return text;
  }
  char buffer[1024] = {};
  const std::size_t read = std::fread(buffer, 1U, sizeof(buffer), file);
  std::fclose(file);
  text.assign(buffer, read);
  return text;
}

void remove_files() noexcept {
  for (const char *path : {kParentOs, kChildOs, kSavedOs}) {
    static_cast<void>(std::remove(path));
  }
}

/// A root material whose "textures" object is `textures`.
std::string root_with(const std::string &textures) {
  return "{\"version\":4,\"textures\":{" + textures + "}}";
}

const engine::renderer::MaterialTextureSlots *slots_of(AssetDatabase *database,
                                                       AssetId id) noexcept {
  return engine::renderer::find_material_texture_slots(database, id);
}

/// Loads `text` as kParentPath, reloading it when it is loaded already;
/// the id, or 0 when refused.
AssetId load_parent(AssetDatabase *database, const std::string &text) {
  if (!write_file(kParentOs, text)) {
    return 0U;
  }
  const AssetId path = engine::content::make_asset_id_from_path(kParentPath);
  const auto id =
      (engine::renderer::find_material_params(database, path) != nullptr)
          ? engine::renderer::reload_material_asset(database, g_catalog,
                                                    kParentPath)
          : engine::renderer::load_material_asset(database, g_catalog,
                                                  kParentPath);
  return id.has_value() ? *id : 0U;
}

/// EXPECTATION: the object form reads as the slot's texture on the
/// second set, a reference or "uvSet" 0 as one on the first, and every
/// other shape of a slot object refuses the load.
int check_reads(AssetDatabase *database, const std::string &ref) {
  const AssetId texture =
      engine::content::make_asset_id_from_path(kTexturePath);
  AssetId id = load_parent(
      database, root_with("\"occlusion\":{\"texture\":\"" + ref +
                          "\",\"uvSet\":1},\"albedo\":\"" + ref + "\""));
  if ((id == 0U) || (slots_of(database, id)->occlusion != texture) ||
      (slots_of(database, id)->albedo != texture) ||
      (slots_of(database, id)->secondUvSet != uv::kOcclusionTexture)) {
    return 10;
  }
  id = load_parent(database,
                   root_with("\"occlusion\":{\"texture\":\"" + ref +
                             "\",\"uvSet\":0},\"emissive\":{\"texture\":\"" +
                             ref + "\"}"));
  if ((id == 0U) || (slots_of(database, id)->secondUvSet != 0U) ||
      (slots_of(database, id)->emissive != texture)) {
    return 11;
  }
  const std::string refused[] = {
      "\"occlusion\":{\"texture\":\"" + ref + "\",\"uvSet\":2}",
      "\"occlusion\":{\"texture\":\"" + ref + "\",\"uvSet\":\"1\"}",
      "\"occlusion\":{\"texture\":\"" + ref + "\",\"scale\":1}",
      "\"occlusion\":{\"uvSet\":1}",
      "\"occlusion\":{\"texture\":null,\"uvSet\":1}"};
  int code = 12;
  for (const std::string &slot : refused) {
    if (load_parent(database, root_with(slot)) != 0U) {
      return code;
    }
    ++code;
  }
  return 0;
}

/// EXPECTATION: a child inherits a slot's set with the slot, and
/// overriding the slot with a plain reference puts it on the first set.
int check_inheritance(AssetDatabase *database, const std::string &ref) {
  const auto parentRef =
      engine::tests::catalog_material(g_catalog, kParentPath);
  const AssetId parent =
      load_parent(database, root_with("\"occlusion\":{\"texture\":\"" + ref +
                                      "\",\"uvSet\":1}"));
  const std::string child =
      std::string("{\"version\":4,\"parent\":\"") + parentRef.text + "\"}";
  if ((parent == 0U) || !write_file(kChildOs, child)) {
    return 20;
  }
  const auto inherits =
      engine::renderer::load_material_asset(database, g_catalog, kChildPath);
  if (!inherits.has_value() ||
      (slots_of(database, *inherits)->secondUvSet != uv::kOcclusionTexture)) {
    return 21;
  }
  const std::string overriding =
      std::string("{\"version\":4,\"parent\":\"") + parentRef.text +
      "\",\"textures\":{\"occlusion\":\"" + ref + "\"}}";
  if (!write_file(kChildOs, overriding) ||
      !engine::renderer::reload_material_asset(database, g_catalog, kChildPath)
           .has_value() ||
      (slots_of(database, *inherits)->secondUvSet != 0U)) {
    return 22;
  }
  return 0;
}

/// EXPECTATION: a save writes the object form for a slot on the second
/// set and a plain reference otherwise, and loads back as it was; the
/// packer's writer, with no catalog, writes the same form.
int check_saves(AssetDatabase *database, const std::string &ref) {
  engine::renderer::MaterialTextureSlots slots{};
  slots.occlusion = engine::content::make_asset_id_from_path(kTexturePath);
  slots.albedo = slots.occlusion;
  slots.secondUvSet = uv::kOcclusionTexture;
  if (!engine::renderer::save_material_asset(
          g_catalog, kSavedPath, engine::renderer::Material{}, slots, {})) {
    return 30;
  }
  const std::string saved = read_file(kSavedOs);
  if ((saved.find("\"albedo\": \"" + ref + "\"") == std::string::npos) ||
      (saved.find("\"texture\": \"" + ref + "\"") == std::string::npos) ||
      (saved.find("\"uvSet\": 1") == std::string::npos)) {
    return 31;
  }
  const auto loaded =
      engine::renderer::load_material_asset(database, g_catalog, kSavedPath);
  if (!loaded.has_value() || (*slots_of(database, *loaded) != slots)) {
    return 32;
  }
  engine::renderer::MaterialTextureRefs refs{};
  const engine::content::AssetMetadata *texture =
      engine::content::find_asset_metadata(g_catalog, slots.occlusion);
  if (texture == nullptr) {
    return 33;
  }
  refs.occlusion = texture->ref;
  refs.secondUvSet = uv::kOcclusionTexture;
  engine::core::JsonWriter writer{engine::core::JsonLayout::Lines};
  engine::renderer::write_material_document(writer,
                                            engine::renderer::Material{}, refs);
  const std::string packed(writer.result(), writer.result_size());
  return (writer.ok() &&
          (packed.find("\"texture\": \"" + ref + "\"") != std::string::npos) &&
          (packed.find("\"uvSet\": 1") != std::string::npos))
             ? 0
             : 34;
}

/// EXPECTATION: an edit of only a slot's set is an edit of that slot.
int check_changed_fields() {
  engine::renderer::MaterialTextureSlots before{};
  before.occlusion = engine::content::make_asset_id_from_path(kTexturePath);
  engine::renderer::MaterialTextureSlots after = before;
  after.secondUvSet = uv::kOcclusionTexture;
  const engine::renderer::Material params{};
  return (engine::renderer::material_changed_fields(params, before, params,
                                                    after) ==
          engine::renderer::material_field::kOcclusionTexture)
             ? 0
             : 40;
}

/// A loader with no device: every texture fails, which the sets do not
/// depend on.
engine::renderer::TextureHandle no_texture(const char * /*path*/,
                                           engine::renderer::TextureColorSpace,
                                           void * /*userData*/) noexcept {
  return engine::renderer::kInvalidTextureHandle;
}

/// EXPECTATION: the texture resolve hands the draw each slot's set with
/// the slot's handle.
int check_resolve(AssetDatabase *database, const std::string &ref) {
  const AssetId id =
      load_parent(database, root_with("\"opacity\":{\"texture\":\"" + ref +
                                      "\",\"uvSet\":1}"));
  if (id == 0U) {
    return 50;
  }
  static_cast<void>(engine::renderer::resolve_material_textures(
      database, g_catalog, &no_texture, nullptr));
  const engine::renderer::Material *params =
      engine::renderer::find_material_params(database, id);
  return ((params != nullptr) && (params->textureUvSets == uv::kOpacityTexture))
             ? 0
             : 51;
}

using Check = int (*)(AssetDatabase *, const std::string &);

int run_with_database(Check check) {
  std::unique_ptr<AssetDatabase> database(new (std::nothrow) AssetDatabase());
  if (database == nullptr) {
    return 2;
  }
  engine::content::clear_asset_catalog(g_catalog);
  const auto texture = engine::tests::catalog_texture(g_catalog, kTexturePath);
  const int result = check(database.get(), texture.text);
  remove_files();
  return result;
}

} // namespace

int main() {
  std::unique_ptr<engine::content::AssetCatalog> catalogOwner(
      new (std::nothrow) engine::content::AssetCatalog());
  if ((catalogOwner == nullptr) || !engine::core::initialize_vfs()) {
    return 1;
  }
  g_catalog = catalogOwner.get();
  if (!engine::core::mount("mat", ".")) {
    engine::core::shutdown_vfs();
    return 3;
  }
  int result = check_changed_fields();
  for (const Check check :
       {&check_reads, &check_inheritance, &check_saves, &check_resolve}) {
    if (result != 0) {
      break;
    }
    result = run_with_database(check);
  }
  engine::core::shutdown_vfs();
  if (result != 0) {
    std::fprintf(stderr, "material_texture_uv_test failed: %d\n", result);
    return result;
  }
  std::printf("material_texture_uv_test: all tests passed\n");
  return 0;
}

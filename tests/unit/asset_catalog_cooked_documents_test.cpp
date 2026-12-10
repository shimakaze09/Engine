// Pins how the mount walk identifies a document a cook produced: a
// ".prefab" that a glTF's cook stamp lists as its output (the model
// prefab) takes the identity the stamp records, the source's GUID with
// the prefab's local id, and is not reported as missing a sidecar, while
// an authored prefab beside it keeps the primary identity of its own
// sidecar. Before this, the walk read every ".prefab" as authored and
// reported a model prefab as unidentified.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <string>
#include <system_error>

#include "../test_harness.h"
#include "engine/content/asset_catalog.h"
#include "engine/content/asset_sidecar.h"

namespace {

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "asset_catalog_cooked_documents_root";
constexpr const char *kPrefix = "kit";

bool write_file(const std::filesystem::path &path, const char *text) {
  std::error_code ec{};
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out << text;
  return out.good();
}

/// Gives `relative` an authored sidecar and returns the GUID it got.
engine::content::AssetGuid identify(const std::filesystem::path &root,
                                    const char *relative) {
  engine::content::AssetSidecar sidecar{};
  sidecar.guid = engine::content::generate_asset_guid();
  return engine::content::write_asset_sidecar(
             (root / relative).string().c_str(), sidecar)
             ? sidecar.guid
             : engine::content::kNilAssetGuid;
}

/// The stamp the cook of model.gltf writes for its mesh and its prefab.
bool write_model_stamp(const std::filesystem::path &root,
                       const engine::content::AssetGuid &source) {
  char guid[engine::content::kAssetGuidTextLength + 1U] = {};
  if (!engine::content::format_asset_guid(source, guid, sizeof(guid))) {
    return false;
  }
  std::string stamp = std::string("SCHEMA 5\nSOURCE_GUID ") + guid + "\n";
  for (const char *output : {"mesh", "prefab"}) {
    char line[96] = {};
    std::snprintf(line, sizeof(line), "ASSET %016llx model.%s\n",
                  static_cast<unsigned long long>(
                      engine::content::asset_local_id(output)),
                  output);
    stamp += line;
  }
  return write_file(root / "model.mesh.cookstamp", stamp.c_str());
}

void test_cooked_prefab_takes_its_stamp_identity() {
  std::error_code ec{};
  std::filesystem::remove_all(kRoot, ec);
  const std::filesystem::path root(kRoot);
  const bool written = write_file(root / "model.gltf", "{}") &&
                       write_file(root / "model.mesh", "cooked") &&
                       write_file(root / "model.prefab", "{}") &&
                       write_file(root / "authored.prefab", "{}");
  const engine::content::AssetGuid source = identify(root, "model.gltf");
  const engine::content::AssetGuid authored = identify(root, "authored.prefab");
  if (!written || !engine::content::asset_guid_is_valid(source) ||
      !engine::content::asset_guid_is_valid(authored) ||
      !write_model_stamp(root, source)) {
    g_tests.fail("the tree could be written");
    return;
  }
  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  if (store == nullptr) {
    g_tests.fail("the store could be allocated");
    return;
  }
  const auto walk =
      engine::content::register_mounted_assets(store.get(), kPrefix, kRoot);
  g_tests.check(walk.unidentified == 0U,
                "no file is reported as having no identity");

  const engine::content::AssetMetadata *model =
      engine::content::find_asset_metadata_by_ref(
          store.get(), engine::core::AssetRef{
                           source, engine::content::asset_local_id("prefab")});
  g_tests.check((model != nullptr) &&
                    (std::strcmp(model->filePath.data(), "kit/model.prefab") ==
                     0) &&
                    (model->typeTag == engine::content::AssetTypeTag::Prefab),
                "the model prefab is the source's sub-asset, typed a prefab");
  const engine::content::AssetMetadata *own =
      engine::content::find_asset_metadata_by_ref(
          store.get(), engine::content::asset_ref_primary(authored));
  g_tests.check((own != nullptr) && (std::strcmp(own->filePath.data(),
                                                 "kit/authored.prefab") == 0),
                "an authored prefab keeps its own sidecar's identity");
  std::filesystem::remove_all(kRoot, ec);
}

} // namespace

int main() {
  test_cooked_prefab_takes_its_stamp_identity();
  return g_tests.finish("asset_catalog_cooked_documents");
}

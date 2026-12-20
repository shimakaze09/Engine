// Pins content::register_cook_outputs, which catalogues what one finished
// cook produced from its stamp without walking the mount again: after a
// walk that found a source with no cooked output, the cook's outputs take
// the identities and dependency edges the stamp records; registering the
// same stamp again keeps every record; an output the stamp names that is
// not on disk is skipped; an output claiming an identity another record
// holds is reported and clears `ok`; and an unreadable stamp or a missing
// argument registers nothing.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <new>
#include <string>
#include <system_error>

#include "../test_harness.h"
#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"

namespace {

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "asset_catalog_cook_outputs_root";
constexpr const char *kPrefix = "kit";

bool write_file(const std::filesystem::path &path, const char *text) {
  std::error_code ec{};
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out << text;
  return out.good();
}

/// Writes `stampName` as the stamp of a cook of `source` that read
/// model.bin and listed each of `outputs` (sub-names of "model.").
bool write_stamp(const char *stampName,
                 const engine::content::AssetGuid &source,
                 std::initializer_list<const char *> outputs,
                 const char *stem) {
  char guid[engine::content::kAssetGuidTextLength + 1U] = {};
  if (!engine::content::format_asset_guid(source, guid, sizeof(guid))) {
    return false;
  }
  std::string stamp = std::string("SCHEMA 5\nSOURCE_GUID ") + guid +
                      "\nDEP_HASH 0123456789abcdef model.bin\n";
  for (const char *output : outputs) {
    char line[128] = {};
    std::snprintf(line, sizeof(line), "ASSET %016llx %s.%s\n",
                  static_cast<unsigned long long>(
                      engine::content::asset_local_id(output)),
                  stem, output);
    stamp += line;
  }
  return write_file(std::filesystem::path(kRoot) / stampName, stamp.c_str());
}

std::string stamp_path(const char *name) {
  return (std::filesystem::path(kRoot) / name).string();
}

/// A mount holding model.gltf (identified, never cooked) and its buffer,
/// walked into `store`; returns the source's GUID, nil on failure.
engine::content::AssetGuid
walk_uncooked_mount(engine::content::AssetCatalog *store) {
  std::error_code ec{};
  std::filesystem::remove_all(kRoot, ec);
  const std::filesystem::path root(kRoot);
  engine::content::AssetSidecar sidecar{};
  sidecar.guid = engine::content::generate_asset_guid();
  if (!write_file(root / "model.gltf", "{}") ||
      !write_file(root / "model.bin", "bytes") ||
      !engine::content::write_asset_sidecar(
          (root / "model.gltf").string().c_str(), sidecar)) {
    return engine::content::kNilAssetGuid;
  }
  static_cast<void>(
      engine::content::register_mounted_assets(store, kPrefix, kRoot));
  return sidecar.guid;
}

const engine::content::AssetMetadata *
find_output(const engine::content::AssetCatalog *store,
            const engine::content::AssetGuid &source, const char *subName) {
  return engine::content::find_asset_metadata_by_ref(
      store, engine::core::AssetRef{source,
                                    engine::content::asset_local_id(subName)});
}

void test_a_first_cook_is_catalogued_from_its_stamp() {
  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  const engine::content::AssetGuid source =
      (store != nullptr) ? walk_uncooked_mount(store.get())
                         : engine::content::kNilAssetGuid;
  if (!engine::content::asset_guid_is_valid(source)) {
    g_tests.fail("the uncooked mount could be written and walked");
    return;
  }
  g_tests.check(find_output(store.get(), source, "mesh") == nullptr,
                "before the cook the catalog has no mesh for the source");

  // The cook: two outputs on disk, and a third the stamp names that is
  // not, as if removed since.
  const std::filesystem::path root(kRoot);
  if (!write_file(root / "model.mesh", "cooked") ||
      !write_file(root / "model.prefab", "{}") ||
      !write_stamp("model.mesh.cookstamp", source, {"mesh", "prefab", "skel"},
                   "model")) {
    g_tests.fail("the cook's outputs could be written");
    return;
  }
  const std::string stamp = stamp_path("model.mesh.cookstamp");
  const auto cook = engine::content::register_cook_outputs(
      store.get(), kPrefix, kRoot, stamp.c_str());
  g_tests.check(cook.ok && (cook.registered == 2U) &&
                    (cook.alreadyKnown == 0U) && (cook.skipped == 1U) &&
                    (cook.refused == 0U),
                "both outputs on disk register; the missing one is skipped");

  const engine::content::AssetMetadata *mesh =
      find_output(store.get(), source, "mesh");
  g_tests.check((mesh != nullptr) &&
                    (std::strcmp(mesh->filePath.data(), "kit/model.mesh") ==
                     0) &&
                    (mesh->typeTag == engine::content::AssetTypeTag::Mesh),
                "the mesh is catalogued under the identity the stamp records");
  g_tests.check(
      (mesh != nullptr) &&
          engine::content::asset_metadata_has_dependency(
              mesh, engine::content::make_asset_id_from_path("kit/model.bin")),
      "the mesh depends on the file its cook read");
  const engine::content::AssetMetadata *prefab =
      find_output(store.get(), source, "prefab");
  g_tests.check((prefab != nullptr) &&
                    (prefab->typeTag == engine::content::AssetTypeTag::Prefab),
                "the model prefab is catalogued as a prefab");

  const auto again = engine::content::register_cook_outputs(
      store.get(), kPrefix, kRoot, stamp.c_str());
  g_tests.check(again.ok && (again.registered == 0U) &&
                    (again.alreadyKnown == 2U) &&
                    (find_output(store.get(), source, "mesh") == mesh),
                "the same stamp again keeps every record");

  // A second output claiming the mesh's identity is a conflict.
  if (!write_file(root / "copy.mesh", "cooked") ||
      !write_stamp("copy.mesh.cookstamp", source, {"mesh"}, "copy")) {
    g_tests.fail("the conflicting cook could be written");
    return;
  }
  const std::string copyStamp = stamp_path("copy.mesh.cookstamp");
  const auto conflict = engine::content::register_cook_outputs(
      store.get(), kPrefix, kRoot, copyStamp.c_str());
  g_tests.check(!conflict.ok && (conflict.registered == 1U) &&
                    (conflict.duplicateRefs == 1U),
                "an output claiming a held identity is reported");
  std::error_code ec{};
  std::filesystem::remove_all(kRoot, ec);
}

void test_nothing_registers_without_a_readable_stamp() {
  std::unique_ptr<engine::content::AssetCatalog> store(
      new (std::nothrow) engine::content::AssetCatalog());
  if ((store == nullptr) ||
      !engine::content::asset_guid_is_valid(walk_uncooked_mount(store.get()))) {
    g_tests.fail("the uncooked mount could be written and walked");
    return;
  }
  const std::size_t records =
      engine::content::asset_catalog_record_count(store.get());
  const std::string missing = stamp_path("absent.mesh.cookstamp");
  const auto unread = engine::content::register_cook_outputs(
      store.get(), kPrefix, kRoot, missing.c_str());
  g_tests.check(!unread.ok && (unread.registered == 0U) &&
                    (engine::content::asset_catalog_record_count(store.get()) ==
                     records),
                "an unreadable stamp registers nothing");
  g_tests.check(!engine::content::register_cook_outputs(nullptr, kPrefix,
                                                        kRoot, missing.c_str())
                     .ok &&
                    !engine::content::register_cook_outputs(
                         store.get(), "", kRoot, missing.c_str())
                         .ok &&
                    !engine::content::register_cook_outputs(
                         store.get(), kPrefix, nullptr, missing.c_str())
                         .ok &&
                    !engine::content::register_cook_outputs(store.get(),
                                                            kPrefix, kRoot, "")
                         .ok,
                "a missing argument registers nothing");
  std::error_code ec{};
  std::filesystem::remove_all(kRoot, ec);
}

} // namespace

int main() {
  test_a_first_cook_is_catalogued_from_its_stamp();
  test_nothing_registers_without_a_readable_stamp();
  return g_tests.finish("asset_catalog_cook_outputs");
}

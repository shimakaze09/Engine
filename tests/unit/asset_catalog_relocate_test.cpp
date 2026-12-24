// Pins content::relocate_asset and the path index under it (#1606): a
// record moved to a new path keeps its id, identity, tags, dependency
// edges and reload generation, and is found by its new path only; a new
// asset at the vacated path gets an id of its own; a refused relocation
// changes nothing; one path holds one record; the index stays right
// through growth and many removals; a mount walk after a move keeps the
// moved record; and a cook catalogued after a move records its edge to
// the moved dependency under the id that dependency kept.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <vector>

#include "../asset_dependents.h"
#include "../test_harness.h"
#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"

namespace {

namespace ct = engine::content;

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "asset_catalog_relocate_root";
constexpr const char *kPrefix = "kit";

std::unique_ptr<ct::AssetCatalog> make_catalog() {
  return std::unique_ptr<ct::AssetCatalog>(new (std::nothrow)
                                               ct::AssetCatalog());
}

/// Registers a record at `path` under the id the catalog gives the path.
ct::AssetId register_at(ct::AssetCatalog *store, const char *path,
                        ct::AssetTypeTag type = ct::AssetTypeTag::Texture) {
  ct::AssetMetadata metadata{};
  metadata.assetId = ct::asset_id_for_path(store, path);
  metadata.typeTag = type;
  ct::write_metadata_path(&metadata.filePath, path);
  return ct::register_asset_metadata(store, metadata) ? metadata.assetId
                                                      : ct::kInvalidAssetId;
}

bool write_file(const std::filesystem::path &path, const char *text) {
  std::error_code ec{};
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out << text;
  return out.good();
}

/// Moves a file and its sidecar on disk, as asset_packer --move does.
bool move_with_sidecar(const std::filesystem::path &from,
                       const std::filesystem::path &to) {
  std::error_code ec{};
  std::filesystem::create_directories(to.parent_path(), ec);
  std::filesystem::rename(from, to, ec);
  if (ec) {
    return false;
  }
  std::filesystem::rename(from.string() + ".meta", to.string() + ".meta", ec);
  return !ec;
}

void test_a_relocated_record_keeps_its_id_and_state() {
  auto store = make_catalog();
  if (store == nullptr) {
    g_tests.fail("a catalog could be allocated");
    return;
  }
  const ct::AssetId texture = register_at(store.get(), "kit/a/coin.png");
  const ct::AssetId material =
      register_at(store.get(), "kit/a/coin.mat", ct::AssetTypeTag::Material);
  ct::AssetMetadata withRef = *ct::find_asset_metadata(store.get(), texture);
  withRef.ref = ct::asset_ref_primary(ct::generate_asset_guid());
  withRef.fileSize = 77U;
  ct::AssetMetadata withEdge = *ct::find_asset_metadata(store.get(), material);
  const bool setUp = (texture != ct::kInvalidAssetId) &&
                     (material != ct::kInvalidAssetId) &&
                     ct::register_asset_metadata(store.get(), withRef) &&
                     ct::asset_metadata_add_dependency(&withEdge, texture) &&
                     ct::register_asset_metadata(store.get(), withEdge) &&
                     ct::note_asset_reloaded(store.get(), texture);
  if (!setUp) {
    g_tests.fail("the records could be registered");
    return;
  }
  const ct::AssetMetadata *before =
      ct::find_asset_metadata(store.get(), texture);
  const std::uint64_t generation = store->generation;

  g_tests.check(ct::relocate_asset(store.get(), texture, "kit/b//coin.png") ==
                    ct::AssetRelocation::Relocated,
                "a record relocates to a free path");
  const ct::AssetMetadata *after =
      ct::find_asset_metadata_by_path(store.get(), "kit/b/coin.png");
  g_tests.check(
      (after == before) && (after->assetId == texture) &&
          (std::strcmp(after->filePath.data(), "kit/b/coin.png") == 0),
      "the same record, under the same id, is at the new path, "
      "stored in its canonical spelling");
  g_tests.check(
      ct::find_asset_metadata_by_path(store.get(), "kit/a/coin.png") == nullptr,
      "nothing answers for the old path");
  g_tests.check(
      (ct::find_asset_metadata_by_ref(store.get(), withRef.ref) == after) &&
          (after->fileSize == 77U) &&
          (ct::asset_reload_generation(store.get(), texture) == 1U),
      "its identity, what else it holds and its reload generation stay");
  ct::AssetId dependents[2] = {};
  g_tests.check((engine::tests::find_asset_dependents(store.get(), texture,
                                                      dependents, 2U) == 1U) &&
                    (dependents[0] == material),
                "the material's edge to it still holds");
  g_tests.check(ct::asset_id_for_path(store.get(), "kit/b/coin.png") == texture,
                "the catalog answers the new path with the id it kept");
  g_tests.check(store->generation == generation + 1U,
                "the catalog's generation moved once");
}

void test_a_new_asset_at_a_vacated_path_gets_a_fresh_id() {
  auto store = make_catalog();
  if (store == nullptr) {
    g_tests.fail("a catalog could be allocated");
    return;
  }
  const ct::AssetId moved = register_at(store.get(), "kit/coin.png");
  if ((moved == ct::kInvalidAssetId) ||
      (ct::relocate_asset(store.get(), moved, "kit/art/coin.png") !=
       ct::AssetRelocation::Relocated)) {
    g_tests.fail("the record could be registered and relocated");
    return;
  }
  const ct::AssetId fresh = ct::asset_id_for_path(store.get(), "kit/coin.png");
  g_tests.check((moved == ct::make_asset_id_from_path("kit/coin.png")) &&
                    (fresh != moved) && (fresh != ct::kInvalidAssetId),
                "the vacated path's hash is held, so a new asset there is "
                "given another id");
  g_tests.check(register_at(store.get(), "kit/coin.png") == fresh,
                "a new asset registers at the vacated path under that id");
  const ct::AssetMetadata *first =
      ct::find_asset_metadata_by_path(store.get(), "kit/coin.png");
  const ct::AssetMetadata *second =
      ct::find_asset_metadata_by_path(store.get(), "kit/art/coin.png");
  g_tests.check((first != nullptr) && (first->assetId == fresh) &&
                    (second != nullptr) && (second->assetId == moved),
                "each path answers with its own record");
  g_tests.check(ct::asset_id_for_path(store.get(), "kit/other.png") ==
                    ct::make_asset_id_from_path("kit/other.png"),
                "a path no move touched still gets its hash");
  g_tests.check(ct::asset_id_for_path(store.get(), "kit/../x.png") ==
                    ct::kInvalidAssetId,
                "a path naming no asset has no id");
}

void test_refused_relocations_change_nothing() {
  auto store = make_catalog();
  if (store == nullptr) {
    g_tests.fail("a catalog could be allocated");
    return;
  }
  const ct::AssetId coin = register_at(store.get(), "kit/coin.png");
  const ct::AssetId gem = register_at(store.get(), "kit/gem.png");
  if ((coin == ct::kInvalidAssetId) || (gem == ct::kInvalidAssetId)) {
    g_tests.fail("the records could be registered");
    return;
  }
  const std::uint64_t generation = store->generation;
  const std::string tooLong = "kit/" + std::string(300U, 'x') + ".png";
  g_tests.check(ct::relocate_asset(store.get(), 0x1234U, "kit/new.png") ==
                    ct::AssetRelocation::NoRecord,
                "an id with no record is refused");
  g_tests.check((ct::relocate_asset(store.get(), coin, nullptr) ==
                 ct::AssetRelocation::InvalidPath) &&
                    (ct::relocate_asset(store.get(), coin, "") ==
                     ct::AssetRelocation::InvalidPath) &&
                    (ct::relocate_asset(store.get(), coin, "kit/../x.png") ==
                     ct::AssetRelocation::InvalidPath) &&
                    (ct::relocate_asset(store.get(), coin, tooLong.c_str()) ==
                     ct::AssetRelocation::InvalidPath),
                "a path naming no asset, or too long to hold whole, is "
                "refused");
  g_tests.check(ct::relocate_asset(store.get(), coin, "kit//gem.png") ==
                    ct::AssetRelocation::PathTaken,
                "a path another record holds is refused");
  g_tests.check(
      (store->generation == generation) &&
          (ct::find_asset_metadata_by_path(store.get(), "kit/coin.png")
               ->assetId == coin) &&
          (ct::find_asset_metadata_by_path(store.get(), "kit/gem.png")
               ->assetId == gem),
      "every refusal leaves the catalog as it was");
  g_tests.check((ct::relocate_asset(store.get(), coin, "kit/./coin.png") ==
                 ct::AssetRelocation::Relocated) &&
                    (store->generation == generation),
                "relocating to the path it is at changes nothing");
}

void test_one_path_holds_one_record() {
  auto store = make_catalog();
  if (store == nullptr) {
    g_tests.fail("a catalog could be allocated");
    return;
  }
  const ct::AssetId coin = register_at(store.get(), "kit/coin.png");
  ct::AssetMetadata second{};
  second.assetId = 0xC0FFEEU;
  ct::write_metadata_path(&second.filePath, "kit//coin.png");
  g_tests.check((coin != ct::kInvalidAssetId) &&
                    !ct::register_asset_metadata(store.get(), second) &&
                    (ct::asset_catalog_record_count(store.get()) == 1U),
                "a second id at a held path is refused");

  ct::AssetMetadata replaced = *ct::find_asset_metadata(store.get(), coin);
  ct::write_metadata_path(&replaced.filePath, "kit/renamed.png");
  g_tests.check(
      ct::register_asset_metadata(store.get(), replaced) &&
          (ct::find_asset_metadata_by_path(store.get(), "kit/renamed.png")
               ->assetId == coin) &&
          (ct::find_asset_metadata_by_path(store.get(), "kit/coin.png") ==
           nullptr),
      "replacing a record with another path moves it in the index");
  ct::AssetMetadata unpathed{};
  unpathed.assetId = 0xBEEFU;
  ct::AssetMetadata unpathedToo{};
  unpathedToo.assetId = 0xF00DU;
  g_tests.check(ct::register_asset_metadata(store.get(), unpathed) &&
                    ct::register_asset_metadata(store.get(), unpathedToo),
                "records with no path are not one path");
}

/// The path every record of the growth test is at after `moved` says
/// whether it moved.
std::string growth_path(std::size_t i, bool moved) {
  char path[64] = {};
  std::snprintf(path, sizeof(path),
                moved ? "kit/moved/%zu.png" : "kit/n/%zu.png", i);
  return path;
}

void test_the_path_index_survives_growth_and_removal() {
  auto store = make_catalog();
  if (store == nullptr) {
    g_tests.fail("a catalog could be allocated");
    return;
  }
  // Moves the first records before the indexes grow and the rest after,
  // so a rebuild and many backward-shift removals both run.
  constexpr std::size_t kRecords = 3000U;
  std::vector<ct::AssetId> ids(kRecords, ct::kInvalidAssetId);
  bool ok = true;
  for (std::size_t i = 0U; i < kRecords; ++i) {
    ids[i] = register_at(store.get(), growth_path(i, false).c_str());
    ok = ok && (ids[i] != ct::kInvalidAssetId);
    if ((i == 400U) || (i == kRecords - 1U)) {
      for (std::size_t m = (i == 400U) ? 0U : 401U; m <= i; m += 3U) {
        ok = ok && (ct::relocate_asset(store.get(), ids[m],
                                       growth_path(m, true).c_str()) ==
                    ct::AssetRelocation::Relocated);
      }
    }
  }
  g_tests.check(ok, "every record registers and every third relocates");
  std::size_t wrong = 0U;
  for (std::size_t i = 0U; i < kRecords; ++i) {
    const bool moved =
        (i <= 400U) ? ((i % 3U) == 0U) : (((i - 401U) % 3U) == 0U);
    const ct::AssetMetadata *here = ct::find_asset_metadata_by_path(
        store.get(), growth_path(i, moved).c_str());
    const ct::AssetMetadata *vacated = ct::find_asset_metadata_by_path(
        store.get(), growth_path(i, !moved).c_str());
    if ((here == nullptr) || (here->assetId != ids[i]) ||
        (vacated != nullptr)) {
      ++wrong;
    }
  }
  g_tests.check(wrong == 0U,
                "every record is found at its current path and none at the "
                "path it left");
}

/// A mount holding textures/coin.png with a sidecar, walked into `store`;
/// returns the texture's id, 0 on failure.
ct::AssetId walk_mount(ct::AssetCatalog *store) {
  std::error_code ec{};
  std::filesystem::remove_all(kRoot, ec);
  const std::filesystem::path png =
      std::filesystem::path(kRoot) / "textures" / "coin.png";
  ct::AssetSidecar sidecar{};
  sidecar.guid = ct::generate_asset_guid();
  if (!write_file(png, "png") ||
      !ct::write_asset_sidecar(png.string().c_str(), sidecar)) {
    return ct::kInvalidAssetId;
  }
  static_cast<void>(ct::register_mounted_assets(store, kPrefix, kRoot));
  return ct::asset_id_for_path(store, "kit/textures/coin.png");
}

void test_a_walk_after_a_move_keeps_the_moved_record() {
  auto store = make_catalog();
  const ct::AssetId coin =
      (store != nullptr) ? walk_mount(store.get()) : ct::kInvalidAssetId;
  const std::filesystem::path root(kRoot);
  if ((coin == ct::kInvalidAssetId) ||
      !move_with_sidecar(root / "textures" / "coin.png",
                         root / "art" / "coin.png") ||
      (ct::relocate_asset(store.get(), coin, "kit/art/coin.png") !=
       ct::AssetRelocation::Relocated)) {
    g_tests.fail("the mount could be walked and its texture moved");
    return;
  }
  const std::size_t records = ct::asset_catalog_record_count(store.get());
  const auto walk = ct::register_mounted_assets(store.get(), kPrefix, kRoot);
  g_tests.check(
      walk.ok && (walk.registered == 0U) &&
          (ct::asset_catalog_record_count(store.get()) == records) &&
          (ct::asset_id_for_path(store.get(), "kit/art/coin.png") == coin),
      "walking the mount again finds the moved file's record and "
      "adds none");
  std::error_code ec{};
  std::filesystem::remove_all(kRoot, ec);
}

void test_a_cook_after_a_move_depends_on_the_kept_id() {
  auto store = make_catalog();
  const ct::AssetId coin =
      (store != nullptr) ? walk_mount(store.get()) : ct::kInvalidAssetId;
  const std::filesystem::path root(kRoot);
  if ((coin == ct::kInvalidAssetId) ||
      !move_with_sidecar(root / "textures" / "coin.png", root / "coin.png") ||
      (ct::relocate_asset(store.get(), coin, "kit/coin.png") !=
       ct::AssetRelocation::Relocated)) {
    g_tests.fail("the mount could be walked and its texture moved");
    return;
  }
  // A cook that read the texture at its new path.
  char guid[ct::kAssetGuidTextLength + 1U] = {};
  const bool formatted =
      ct::format_asset_guid(ct::generate_asset_guid(), guid, sizeof(guid));
  char asset[64] = {};
  std::snprintf(asset, sizeof(asset), "ASSET %016llx model.mesh\n",
                static_cast<unsigned long long>(ct::asset_local_id("mesh")));
  const std::string stamp = std::string("SCHEMA 5\nSOURCE_GUID ") + guid +
                            "\nDEP_HASH 0123456789abcdef coin.png\n" + asset;
  const std::filesystem::path stampPath = root / "model.mesh.cookstamp";
  if (!formatted || !write_file(root / "model.mesh", "cooked") ||
      !write_file(stampPath, stamp.c_str())) {
    g_tests.fail("the cook could be written");
    return;
  }
  const auto cook = ct::register_cook_outputs(store.get(), kPrefix, kRoot,
                                              stampPath.string().c_str());
  const ct::AssetMetadata *mesh =
      ct::find_asset_metadata_by_path(store.get(), "kit/model.mesh");
  g_tests.check(cook.ok && (mesh != nullptr) &&
                    ct::asset_metadata_has_dependency(mesh, coin) &&
                    (coin != ct::make_asset_id_from_path("kit/coin.png")),
                "the mesh depends on the moved texture's kept id, not the "
                "hash of its new path");
  std::error_code ec{};
  std::filesystem::remove_all(kRoot, ec);
}

} // namespace

int main() {
  test_a_relocated_record_keeps_its_id_and_state();
  test_a_new_asset_at_a_vacated_path_gets_a_fresh_id();
  test_refused_relocations_change_nothing();
  test_one_path_holds_one_record();
  test_the_path_index_survives_growth_and_removal();
  test_a_walk_after_a_move_keeps_the_moved_record();
  test_a_cook_after_a_move_depends_on_the_kept_id();
  return g_tests.finish("asset_catalog_relocate");
}

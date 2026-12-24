// Pins what walking a mount again does to the catalog, which is how the
// editor takes in files changed outside it (#1637): a new file gets a
// record; a file moved, renamed or respelled together with its sidecar, or
// a cook's outputs with their stamp, keeps its record and id, also when
// files took one another's names or the place of one that is gone, whose
// record then makes way; a copy does not take them while the original is
// there; a record takes the identity its file was given since, unless
// another asset has it; the record of a file that is gone stays, and so does
// another mount's; a folder that cannot be read hides no other; and an
// unchanged mount leaves the catalog as it was. What a cook makes is identified
// the same way. What waits for its model's cook is no error and no news, nor is
// a file that came once the others had their identities an error; what a cook
// made that no stamp lists any more is. Models renamed with what they were
// cooked to are asset_catalog_renamed_cook_test.cpp's.

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "../cook_fixture.h"
#include "../test_harness.h"
#include "../unreadable_folder.h"
#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/document_mark.h"
#include "engine/core/logging.h"
#include "walked_mount_fixture.h"

namespace {

using namespace engine::tests::walked_mount;

/// Moves two files and their sidecars into each other's places.
bool swap_with_sidecars(const fs::path &a, const fs::path &b) {
  const fs::path aside = a.parent_path() / "aside.png";
  return move_with_sidecar(a, aside) && move_with_sidecar(b, a) &&
         move_with_sidecar(aside, b);
}

bool copy_with_sidecar(const fs::path &from, const fs::path &to) {
  std::error_code ec{};
  return fs::copy_file(from, to, ec) &&
         fs::copy_file(from.string() + ".meta", to.string() + ".meta", ec);
}

/// Writes the stamp of a cook of `source` whose one output is `output`, beside
/// it.
bool write_stamp(const fs::path &output, const ct::AssetGuid &source) {
  const std::string name = output.filename().string();
  return write_file(
      output.string() + ".cookstamp",
      engine::tests::asset_stamp_text(source, {name.c_str()}).c_str());
}

void test_an_unchanged_mount_leaves_the_catalog_alone() {
  const WalkedMount mount{};
  if (!mount.ready) {
    g_tests.fail("the mount could be written and walked");
    return;
  }
  const std::uint64_t generation = mount.store->generation;
  const ct::MountRegistration again = mount.walk();
  g_tests.check(again.ok && (again.alreadyKnown == 2U) &&
                    (again.registered == 0U) && (again.relocated == 0U) &&
                    (again.reidentified == 0U),
                "walking an unchanged mount again finds nothing new");
  g_tests.check(mount.store->generation == generation,
                "and does not touch the catalog");
}

void test_a_new_file_gets_a_record() {
  const WalkedMount mount{};
  const fs::path added = mount.root / "textures" / "ruby.png";
  if (!mount.ready || !write_file(added, "ruby")) {
    g_tests.fail("a file could be added to a walked mount");
    return;
  }
  const ct::AssetGuid ruby = identify(added);
  const ct::MountRegistration again = mount.walk();
  const ct::AssetMetadata *record = mount.find(ruby);
  g_tests.check(again.ok && (again.registered == 1U) &&
                    (again.alreadyKnown == 2U) && (again.relocated == 0U),
                "one file is new");
  g_tests.check(
      (record != nullptr) &&
          (std::strcmp(record->filePath.data(), "kit/textures/ruby.png") == 0),
      "and its identity finds it");
}

void test_a_moved_files_record_follows_it() {
  const WalkedMount mount{};
  if (!mount.ready ||
      !move_with_sidecar(mount.coin_path(), mount.root / "art" / "token.png")) {
    g_tests.fail("a file could be moved in a walked mount");
    return;
  }
  const std::size_t records = ct::asset_catalog_record_count(mount.store.get());
  std::vector<ct::RelocatedAsset> relocated{};
  const ct::MountRegistration again = mount.walk(&relocated);
  g_tests.check(again.ok && (again.relocated == 1U) &&
                    (again.registered == 0U) && (again.alreadyKnown == 1U),
                "a file moved and renamed outside the editor is found moved");
  g_tests.check(
      is_at(mount.find(mount.coinGuid), mount.coin, "kit/art/token.png") &&
          (ct::asset_catalog_record_count(mount.store.get()) == records),
      "its record follows it, under the id it had");
  g_tests.check((relocated.size() == 1U) &&
                    says(move_of(relocated, mount.coin),
                         "kit/textures/coin.png", "kit/art/token.png", false),
                "the walk lists where it was and where it is");
}

void test_swapped_files_keep_their_records() {
  const WalkedMount mount{};
  if (!mount.ready ||
      !swap_with_sidecars(mount.coin_path(), mount.gem_path())) {
    g_tests.fail("two files could take each other's names");
    return;
  }
  const std::size_t records = ct::asset_catalog_record_count(mount.store.get());
  std::vector<ct::RelocatedAsset> relocated{};
  const ct::MountRegistration again = mount.walk(&relocated);
  g_tests.check(
      again.ok && (again.relocated == 2U) && (again.reidentified == 0U) &&
          (again.alreadyKnown == 0U) &&
          (ct::asset_catalog_record_count(mount.store.get()) == records),
      "files that took each other's names are found moved");
  g_tests.check(
      is_at(mount.find(mount.coinGuid), mount.coin, "kit/textures/gem.png") &&
          is_at(mount.find(mount.gemGuid), mount.gem, "kit/textures/coin.png"),
      "and each keeps its own record");
  g_tests.check((relocated.size() == 2U) &&
                    says(move_of(relocated, mount.coin),
                         "kit/textures/coin.png", "kit/textures/gem.png",
                         false) &&
                    says(move_of(relocated, mount.gem), "kit/textures/gem.png",
                         "kit/textures/coin.png", false),
                "the walk lists each once, from where it was before");
}

/// A new version takes the name of the old one, which is kept beside it.
void test_a_chain_of_renames_keeps_every_record() {
  const WalkedMount mount{};
  const fs::path textures = mount.root / "textures";
  if (!mount.ready ||
      !move_with_sidecar(mount.gem_path(), textures / "gem_old.png") ||
      !move_with_sidecar(mount.coin_path(), mount.gem_path())) {
    g_tests.fail("a file could take the name another one gave up");
    return;
  }
  const ct::MountRegistration again = mount.walk();
  g_tests.check(again.ok && (again.relocated == 2U) &&
                    (again.registered == 0U) && (again.reidentified == 0U),
                "a file and the one that took its name are both found moved");
  g_tests.check(
      is_at(mount.find(mount.coinGuid), mount.coin, "kit/textures/gem.png") &&
          is_at(mount.find(mount.gemGuid), mount.gem,
                "kit/textures/gem_old.png"),
      "and each keeps its own record");
}

void test_a_respelled_files_record_follows_it() {
  const WalkedMount mount{};
  if (!mount.ready ||
      !move_with_sidecar(mount.coin_path(),
                         mount.root / "textures" / "Coin.png")) {
    g_tests.fail("a file could be respelled in a walked mount");
    return;
  }
  const ct::MountRegistration again = mount.walk();
  g_tests.check(
      again.ok && (again.relocated == 1U) &&
          is_at(mount.find(mount.coinGuid), mount.coin,
                "kit/textures/Coin.png"),
      "a file whose letters' case alone changed keeps its record, on a file "
      "system that folds case too");
}

void test_cooked_outputs_follow_their_stamp() {
  const WalkedMount mount{};
  const fs::path source = mount.root / "props" / "crate.gltf";
  const fs::path mesh = mount.root / "props" / "crate.mesh";
  if (!mount.ready || !write_file(source, "{}") || !write_file(mesh, "mesh")) {
    g_tests.fail("a cooked model could be added to a walked mount");
    return;
  }
  const ct::AssetGuid crate = identify(source);
  if (!write_stamp(mesh, crate) || !mount.walk().ok) {
    g_tests.fail("the cooked model could be walked");
    return;
  }
  const ct::AssetRef meshRef{crate, ct::asset_local_id("mesh")};
  const ct::AssetMetadata *before =
      ct::find_asset_metadata_by_ref(mount.store.get(), meshRef);
  const ct::AssetId id =
      (before != nullptr) ? before->assetId : ct::kInvalidAssetId;

  std::error_code ec{};
  fs::rename(mount.root / "props", mount.root / "boxes", ec);
  const ct::MountRegistration again = mount.walk();
  g_tests.check(!ec && again.ok && (again.relocated == 1U) &&
                    (again.registered == 0U),
                "a folder renamed outside the editor moves what was cooked "
                "in it");
  g_tests.check(
      is_at(ct::find_asset_metadata_by_ref(mount.store.get(), meshRef), id,
            "kit/boxes/crate.mesh"),
      "the mesh keeps its record and id");
}

void test_a_copy_does_not_take_the_record() {
  const WalkedMount mount{};
  std::error_code ec{};
  const fs::path copy = mount.root / "textures" / "coin copy.png";
  if (mount.ready) {
    fs::copy_file(mount.coin_path(), copy, ec);
    if (!ec) {
      fs::copy_file(mount.coin_path().string() + ".meta",
                    copy.string() + ".meta", ec);
    }
  }
  if (!mount.ready || ec) {
    g_tests.fail("a file could be copied in a walked mount");
    return;
  }
  const ct::MountRegistration again = mount.walk();
  g_tests.check(!again.ok && (again.duplicateRefs == 1U) &&
                    (again.relocated == 0U) && (again.registered == 1U),
                "a copy with the original's sidecar is reported, not taken "
                "for a move");
  g_tests.check(
      is_at(mount.find(mount.coinGuid), mount.coin, "kit/textures/coin.png"),
      "the original keeps its record");
}

void test_a_record_takes_the_identity_given_since() {
  const WalkedMount mount{};
  const fs::path added = mount.root / "textures" / "ruby.png";
  if (!mount.ready || !write_file(added, "ruby")) {
    g_tests.fail("a file could be added to a walked mount");
    return;
  }
  const ct::MountRegistration without = mount.walk();
  const ct::AssetId id =
      ct::asset_id_for_path(mount.store.get(), "kit/textures/ruby.png");
  const ct::AssetMetadata *found =
      ct::find_asset_metadata(mount.store.get(), id);
  if (found == nullptr) {
    g_tests.fail("a file with no sidecar is catalogued");
    return;
  }
  ct::AssetMetadata loaded = *found;
  loaded.fileSize = 77U;
  g_tests.check(!without.ok && (without.unidentified == 1U) &&
                    ct::register_asset_metadata(mount.store.get(), loaded) &&
                    ct::note_asset_reloaded(mount.store.get(), id),
                "a file with no sidecar is catalogued without an identity");

  const ct::AssetGuid ruby = identify(added);
  const ct::MountRegistration again = mount.walk();
  g_tests.check(again.ok && (again.reidentified == 1U) &&
                    (again.alreadyKnown == 3U) && (again.registered == 0U),
                "given its sidecar since, its record takes the identity");
  g_tests.check(is_at(mount.find(ruby), id, "kit/textures/ruby.png") &&
                    (found->fileSize == 77U) &&
                    (ct::asset_reload_generation(mount.store.get(), id) == 1U),
                "and keeps its id, what else it holds and its reload count");
}

void test_a_held_identity_is_not_taken() {
  const WalkedMount mount{};
  std::error_code ec{};
  if (mount.ready) {
    fs::copy_file(mount.coin_path().string() + ".meta",
                  mount.gem_path().string() + ".meta",
                  fs::copy_options::overwrite_existing, ec);
  }
  if (!mount.ready || ec) {
    g_tests.fail("a sidecar could be copied over another");
    return;
  }
  const ct::MountRegistration again = mount.walk();
  g_tests.check(!again.ok && (again.duplicateRefs == 1U) &&
                    (again.reidentified == 0U),
                "a sidecar copied over another's is reported");
  g_tests.check(
      is_at(mount.find(mount.coinGuid), mount.coin, "kit/textures/coin.png") &&
          is_at(mount.find(mount.gemGuid), mount.gem, "kit/textures/gem.png"),
      "both records keep the identity they had");
}

/// The other asset is deleted, and its name given to this one and its old
/// name to a third: every reference to any of them stays its own.
void test_a_file_put_in_anothers_place_keeps_its_record() {
  const WalkedMount mount{};
  if (!mount.ready || !remove_with_sidecar(mount.gem_path()) ||
      !move_with_sidecar(mount.coin_path(), mount.gem_path()) ||
      !write_file(mount.coin_path(), "another")) {
    g_tests.fail("a file could be moved over another");
    return;
  }
  const ct::AssetGuid third = identify(mount.coin_path());
  std::vector<ct::RelocatedAsset> relocated{};
  const ct::MountRegistration again = mount.walk(&relocated);
  g_tests.check(
      again.ok && (again.relocated == 1U) && (again.reidentified == 0U) &&
          (again.registered == 1U) &&
          is_at(mount.find(mount.coinGuid), mount.coin, "kit/textures/gem.png"),
      "a file put in the place of one that is gone keeps its record");
  const ct::AssetMetadata *gone = mount.find(mount.gemGuid);
  g_tests.check(is_at(gone, mount.gem, "kit/textures/gem.png~") &&
                    says(move_of(relocated, mount.gem), "kit/textures/gem.png",
                         "kit/textures/gem.png~", true),
                "the record of the one that is gone keeps its identity and "
                "makes way, to where no file is found");
  const ct::AssetMetadata *newcomer = mount.find(third);
  g_tests.check((newcomer != nullptr) && (newcomer->assetId != mount.coin) &&
                    (newcomer->assetId != mount.gem) &&
                    (std::strcmp(newcomer->filePath.data(),
                                 "kit/textures/coin.png") == 0),
                "and a file at the first one's old path gets a record of its "
                "own");

  // The same again, so that a second record has to make way at that path.
  if (!remove_with_sidecar(mount.gem_path()) ||
      !move_with_sidecar(mount.coin_path(), mount.gem_path())) {
    g_tests.fail("a file could be moved over another a second time");
    return;
  }
  const ct::MountRegistration last = mount.walk();
  g_tests.check(
      last.ok && (last.relocated == 1U) &&
          is_at(mount.find(mount.gemGuid), mount.gem,
                "kit/textures/gem.png~") &&
          is_at(mount.find(mount.coinGuid), mount.coin,
                "kit/textures/gem.png~~") &&
          is_at(mount.find(third), newcomer->assetId, "kit/textures/gem.png"),
      "and so does the next one it happens to");
}

/// The copy is what is left, so what named the original names it.
void test_a_copy_takes_over_from_a_deleted_original() {
  const WalkedMount mount{};
  const fs::path copy = mount.root / "textures" / "coin copy.png";
  if (!mount.ready || !copy_with_sidecar(mount.coin_path(), copy)) {
    g_tests.fail("a file could be copied in a walked mount");
    return;
  }
  const ct::MountRegistration both = mount.walk();
  const ct::AssetId copied =
      ct::asset_id_for_path(mount.store.get(), "kit/textures/coin copy.png");
  if (both.ok || !remove_with_sidecar(mount.coin_path())) {
    g_tests.fail("the original could be deleted");
    return;
  }
  const ct::MountRegistration again = mount.walk();
  g_tests.check(again.ok && (again.relocated == 1U) &&
                    is_at(mount.find(mount.coinGuid), mount.coin,
                          "kit/textures/coin copy.png"),
                "once the original is deleted its record goes to the copy");
  g_tests.check(is_at(ct::find_asset_metadata(mount.store.get(), copied),
                      copied, "kit/textures/coin copy.png~"),
                "and the copy's own makes way");
}

/// Two files that both carry a moved one's identity: one of them is it.
void test_a_file_moved_twice_goes_to_one_place() {
  const WalkedMount mount{};
  const fs::path textures = mount.root / "textures";
  if (!mount.ready ||
      !copy_with_sidecar(mount.coin_path(), textures / "b.png") ||
      !move_with_sidecar(mount.coin_path(), textures / "a.png")) {
    g_tests.fail("a file could be copied, then renamed");
    return;
  }
  const ct::MountRegistration again = mount.walk();
  g_tests.check(
      !again.ok && (again.relocated == 1U) && (again.registered == 1U) &&
          (again.duplicateRefs == 1U) &&
          is_at(mount.find(mount.coinGuid), mount.coin, "kit/textures/a.png"),
      "the first by path has the record, and the other is reported");
}

/// A file whose sidecar is lost may still be the one its record is for.
void test_a_file_without_its_sidecar_has_not_left() {
  const WalkedMount mount{};
  const fs::path copy = mount.root / "textures" / "copy.png";
  std::error_code ec{};
  if (!mount.ready || !copy_with_sidecar(mount.coin_path(), copy) ||
      !fs::remove(mount.coin_path().string() + ".meta", ec)) {
    g_tests.fail("a copy could be made, and the original's sidecar deleted");
    return;
  }
  const ct::MountRegistration again = mount.walk();
  g_tests.check((again.relocated == 0U) &&
                    is_at(mount.find(mount.coinGuid), mount.coin,
                          "kit/textures/coin.png"),
                "a file that is there without an identity keeps its record");
}

void test_an_unreadable_folder_hides_no_other() {
  const WalkedMount mount{};
  const engine::tests::UnreadableFolder deep(mount.root, "topaz.png");
  if (!deep.made) {
    std::printf("no folder is unreadable here; the case is skipped\n");
    return;
  }
  const fs::path added = mount.root / "zoo" / "lion.png";
  if (!mount.ready || !write_file(added, "lion")) {
    g_tests.fail("a file could be added beside the folder");
    return;
  }
  const ct::AssetGuid lion = identify(added);
  const ErrorCount log{};
  const ct::MountRegistration again = mount.walk();
  g_tests.check(!again.ok && (again.registered == 1U) &&
                    (again.alreadyKnown == 2U) && (mount.find(lion) != nullptr),
                "a folder that cannot be read leaves out only what is in it");
  g_tests.check(log.errors == 0, "which is a warning and no error");
}

/// A model copied in with what an earlier cook made of it, but no stamp.
void test_a_document_awaiting_its_cook_is_no_error() {
  const WalkedMount mount{};
  const fs::path model = mount.root / "hero.gltf";
  if (!mount.ready || !write_file(model, "{}") ||
      !write_file(mount.root / "hero.Red.mat", "{}") ||
      !write_file(mount.root / "hero.prefab", "{}")) {
    g_tests.fail("a model and its documents could be added");
    return;
  }
  const ct::AssetGuid hero = identify(model);
  const ErrorCount log{};
  const ct::MountRegistration waiting = mount.walk();
  g_tests.check((waiting.awaitingIdentity == 2U) &&
                    (waiting.unidentified == 0U) && !waiting.ok &&
                    (log.errors == 0),
                "documents an unfinished cook may have made wait for it, and "
                "are no error");
  g_tests.check(log.told == 0, "nor news, since the cook will tell");
  const ct::AssetId prefab =
      ct::asset_id_for_path(mount.store.get(), "kit/hero.prefab");
  if (!write_stamp(mount.root / "hero.prefab", hero)) {
    g_tests.fail("the model's stamp could be written");
    return;
  }
  // The stamp a cook writes is named after the mesh.
  std::error_code ec{};
  fs::rename(mount.root / "hero.prefab.cookstamp",
             mount.root / "hero.mesh.cookstamp", ec);
  const ct::MountRegistration after = mount.walk();
  g_tests.check(!ec && (after.reidentified == 1U) &&
                    is_at(ct::find_asset_metadata_by_ref(
                              mount.store.get(),
                              ct::AssetRef{hero, ct::asset_local_id("prefab")}),
                          prefab, "kit/hero.prefab"),
                "once it has finished, what its stamp names has the model's "
                "identity");
}

/// Nothing but another cook of the model gives such a document an identity, so
/// it is named every time, also once every file has its own.
void test_a_document_no_stamp_lists_any_more_is_an_error() {
  const WalkedMount mount{};
  const fs::path model = mount.root / "hero.gltf";
  if (!mount.ready || !write_file(model, "{}") ||
      !write_file(mount.root / "hero.mesh", "mesh")) {
    g_tests.fail("a cooked model could be added");
    return;
  }
  const ct::AssetGuid hero = identify(model);
  const std::optional<std::string> cooked =
      ct::marked_document("{\n  \"roughness\": 0.5\n}\n",
                          ct::document_origin({hero, "hero"}, "hero.Red.mat"));
  if (!cooked.has_value() ||
      !write_file(mount.root / "hero.Red.mat", cooked->c_str()) ||
      !write_stamp(mount.root / "hero.mesh", hero)) {
    g_tests.fail("its last cook could be followed by an older stamp");
    return;
  }
  const ErrorCount log{};
  const ct::MountRegistration walk = mount.walk(nullptr, true);
  g_tests.check(!walk.ok && (walk.unidentified == 1U) &&
                    (walk.awaitingIdentity == 0U) && (log.errors == 2),
                "a document a finished cook made has no identity to wait for, "
                "and is named");
  g_tests.check(write_stamp(mount.root / "hero.Red.mat", hero) &&
                    mount.walk(nullptr, true).ok && (log.errors == 2),
                "until a stamp lists it");
}

/// The editor gives every file its identity, then walks: what a copy that is
/// still under way brings in between has none.
void test_a_file_that_came_since_is_no_error() {
  const WalkedMount mount{};
  const fs::path late = mount.root / "textures" / "late.png";
  const fs::path broken = mount.root / "textures" / "broken.png";
  if (!mount.ready || !write_file(late, "late")) {
    g_tests.fail("a file could be added to a walked mount");
    return;
  }
  const ErrorCount log{};
  const ct::MountRegistration since = mount.walk(nullptr, true);
  g_tests.check(!since.ok && (since.registered == 1U) &&
                    (since.awaitingIdentity == 1U) &&
                    (since.unidentified == 0U) && (log.errors == 0),
                "a file that came after the others had their identities is "
                "catalogued without a word");
  const ct::AssetId id =
      ct::asset_id_for_path(mount.store.get(), "kit/textures/late.png");
  const ct::AssetGuid guid = identify(late);
  const ct::MountRegistration next = mount.walk(nullptr, true);
  g_tests.check(next.ok && (next.reidentified == 1U) &&
                    is_at(mount.find(guid), id, "kit/textures/late.png"),
                "and takes its identity once it has one");
  g_tests.check(write_file(broken, "broken") &&
                    write_file(broken.string() + ".meta", "{ not a sidecar") &&
                    (mount.walk(nullptr, true).unidentified == 1U) &&
                    (log.errors > 0),
                "one whose sidecar will not read is an error all the same");
}

void test_a_gone_files_record_stays() {
  const WalkedMount mount{};
  std::error_code ec{};
  if (mount.ready) {
    fs::remove(mount.gem_path(), ec);
    fs::remove(mount.gem_path().string() + ".meta", ec);
  }
  const ct::MountRegistration again = mount.walk();
  g_tests.check(
      mount.ready && again.ok && (again.alreadyKnown == 1U) &&
          is_at(mount.find(mount.gemGuid), mount.gem, "kit/textures/gem.png"),
      "a deleted file's record stays for what still names it");
}

void test_another_mounts_record_is_left_alone() {
  const WalkedMount mount{};
  // A package's asset, whose folder this walk does not look into.
  ct::AssetMetadata packaged{};
  packaged.assetId =
      ct::asset_id_for_path(mount.store.get(), "packages/gems/topaz.png");
  packaged.typeTag = ct::AssetTypeTag::Texture;
  packaged.ref = ct::asset_ref_primary(ct::generate_asset_guid());
  ct::write_metadata_path(&packaged.filePath, "packages/gems/topaz.png");
  ct::AssetSidecar sidecar{};
  sidecar.guid = packaged.ref.guid;
  const fs::path claimed = mount.root / "textures" / "topaz.png";
  if (!mount.ready ||
      !ct::register_asset_metadata(mount.store.get(), packaged) ||
      !write_file(claimed, "topaz") ||
      !ct::write_asset_sidecar(claimed.string().c_str(), sidecar)) {
    g_tests.fail("a packaged asset's identity could be copied");
    return;
  }
  const ct::MountRegistration again = mount.walk();
  g_tests.check(
      !again.ok && (again.duplicateRefs == 1U) && (again.relocated == 0U) &&
          is_at(ct::find_asset_metadata_by_ref(mount.store.get(), packaged.ref),
                packaged.assetId, "packages/gems/topaz.png"),
      "a packaged asset's record does not move to a file of the "
      "project's");
}

void test_a_cook_identifies_the_record_of_its_output() {
  const WalkedMount mount{};
  const fs::path source = mount.root / "crate.gltf";
  const fs::path mesh = mount.root / "crate.mesh";
  if (!mount.ready || !write_file(source, "{}") || !write_file(mesh, "mesh")) {
    g_tests.fail("a model could be added to a walked mount");
    return;
  }
  const ct::AssetGuid crate = identify(source);
  const ErrorCount said{};
  const ct::MountRegistration unstamped = mount.walk();
  const ct::AssetId id =
      ct::asset_id_for_path(mount.store.get(), "kit/crate.mesh");
  g_tests.check((unstamped.awaitingIdentity == 1U) &&
                    (unstamped.unidentified == 0U) && write_stamp(mesh, crate),
                "a mesh no stamp names waits for the cook of its model");
  g_tests.check(said.told == 0, "without a word to the author");
  const ct::MountRegistration cook =
      ct::register_cook_outputs(mount.store.get(), kPrefix, g_root,
                                (mesh.string() + ".cookstamp").c_str());
  g_tests.check(cook.ok && (cook.alreadyKnown == 1U) &&
                    (cook.reidentified == 1U) &&
                    is_at(ct::find_asset_metadata_by_ref(
                              mount.store.get(),
                              ct::AssetRef{crate, ct::asset_local_id("mesh")}),
                          id, "kit/crate.mesh"),
                "once a cook stamps it, its record takes that identity");
  const ErrorCount log{};
  g_tests.check(write_file(mount.root / "crate.walk.anim", "anim") &&
                    write_file(mount.root / "rock.mesh", "mesh") &&
                    (mount.walk().unidentified == 2U) && (log.errors > 0),
                "a file that cook does not name, and a mesh with no model, "
                "have none to wait for, which is an error");
}

} // namespace

int main() {
  g_root = "asset_catalog_rewalk_root";
  if (!engine::core::initialize_logging()) {
    g_tests.fail("start logging");
    return g_tests.finish("asset_catalog_rewalk_test");
  }
  test_an_unchanged_mount_leaves_the_catalog_alone();
  test_a_new_file_gets_a_record();
  test_a_moved_files_record_follows_it();
  test_swapped_files_keep_their_records();
  test_a_chain_of_renames_keeps_every_record();
  test_a_respelled_files_record_follows_it();
  test_cooked_outputs_follow_their_stamp();
  test_a_copy_does_not_take_the_record();
  test_a_record_takes_the_identity_given_since();
  test_a_held_identity_is_not_taken();
  test_a_file_put_in_anothers_place_keeps_its_record();
  test_a_copy_takes_over_from_a_deleted_original();
  test_a_file_moved_twice_goes_to_one_place();
  test_a_file_without_its_sidecar_has_not_left();
  test_an_unreadable_folder_hides_no_other();
  test_a_document_awaiting_its_cook_is_no_error();
  test_a_document_no_stamp_lists_any_more_is_an_error();
  test_a_file_that_came_since_is_no_error();
  test_a_gone_files_record_stays();
  test_another_mounts_record_is_left_alone();
  test_a_cook_identifies_the_record_of_its_output();
  engine::core::shutdown_logging();
  return g_tests.finish("asset_catalog_rewalk_test");
}

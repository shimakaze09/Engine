// Pins what walking a mount again does to the records of what a model was
// cooked to, when the model has another name (#1637). Renamed whole outside the
// editor, its stamp having the names of before, each file keeps its record and
// id, also when two models swapped names or another has the first one's by now;
// its next cook moves none of them. Renamed alone, its files being another
// model's by now, its records make way until it is cooked again, and then have
// their files; those of a model that is gone go to the one in its place.

#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <vector>

#include "../cook_fixture.h"
#include "../model_files.h"
#include "../test_harness.h"
#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/core/logging.h"
#include "walked_mount_fixture.h"

namespace {

using namespace engine::tests::walked_mount;

/// Writes the stamp of a cook of `source` in the mount's folder that made
/// `name`.mesh and the clip `name`.walk.anim, and returns its path; "" when
/// that failed.
std::string stamp_model(const WalkedMount &mount, const ct::AssetGuid &source,
                        const std::string &name) {
  const std::string mesh = name + ".mesh";
  const std::string walk = name + ".walk.anim";
  const std::string stamp = (mount.root / (mesh + ".cookstamp")).string();
  return write_file(stamp, engine::tests::asset_stamp_text(
                               source, {mesh.c_str(), walk.c_str()})
                               .c_str())
             ? stamp
             : std::string{};
}

/// Puts a model `name`.gltf in the mount's folder with all its cook made, over
/// what has those names there, and returns its new identity; nil when that
/// failed.
ct::AssetGuid add_cooked_model(const WalkedMount &mount,
                               const std::string &name) {
  const fs::path model = mount.root / (name + ".gltf");
  if (!write_file(model, "{}") ||
      !write_file(mount.root / (name + ".mesh"), "mesh") ||
      !write_file(mount.root / (name + ".walk.anim"), "anim")) {
    return ct::kNilAssetGuid;
  }
  const ct::AssetGuid guid = identify(model);
  return stamp_model(mount, guid, name).empty() ? ct::kNilAssetGuid : guid;
}

/// A mount walked again with the cooked model hero.gltf in it.
struct MountedHero final {
  WalkedMount mount{};
  ct::AssetGuid guid = add_cooked_model(mount, "hero");
  ct::AssetId mesh = ct::kInvalidAssetId;
  ct::AssetId walk = ct::kInvalidAssetId;
  bool ready = false;

  MountedHero() {
    ready = mount.ready && ct::asset_guid_is_valid(guid) && mount.walk().ok;
    mesh = ct::asset_id_for_path(mount.store.get(), "kit/hero.mesh");
    walk = ct::asset_id_for_path(mount.store.get(), "kit/hero.walk.anim");
  }

  bool rename(const char *from, const char *to) const {
    return engine::tests::rename_files_named_after(mount.root, from, to);
  }
};

/// The record of what the cook of `source` made under `subName`.
const ct::AssetMetadata *cooked_record(const WalkedMount &mount,
                                       const ct::AssetGuid &source,
                                       const char *subName) {
  return ct::find_asset_metadata_by_ref(
      mount.store.get(), ct::AssetRef{source, ct::asset_local_id(subName)});
}

/// A file manager gives a model and all it was cooked to another name, which
/// the stamp among them does not hold.
void test_outputs_renamed_with_their_source() {
  const MountedHero hero{};
  if (!hero.ready || !hero.rename("hero", "knight")) {
    g_tests.fail("a cooked model could be walked, then renamed with all of it");
    return;
  }
  const ErrorCount log{};
  std::vector<ct::RelocatedAsset> moved{};
  const ct::MountRegistration again = hero.mount.walk(&moved);
  g_tests.check(again.ok && (again.relocated == 2U) &&
                    (again.registered == 0U) && (again.reidentified == 0U) &&
                    (log.errors == 0),
                "what was renamed with a model has moved with it");
  g_tests.check(is_at(cooked_record(hero.mount, hero.guid, "mesh"), hero.mesh,
                      "kit/knight.mesh") &&
                    is_at(cooked_record(hero.mount, hero.guid, "walk.anim"),
                          hero.walk, "kit/knight.walk.anim"),
                "each file keeps the record it had");
  g_tests.check(says(move_of(moved, hero.mesh), "kit/hero.mesh",
                     "kit/knight.mesh", false) &&
                    says(move_of(moved, hero.walk), "kit/hero.walk.anim",
                         "kit/knight.walk.anim", false),
                "and where each went is listed");

  moved.clear();
  const std::string stamp = stamp_model(hero.mount, hero.guid, "knight");
  const ct::MountRegistration cook = ct::register_cook_outputs(
      hero.mount.store.get(), kPrefix, g_root, stamp.c_str(), &moved);
  g_tests.check(cook.ok && (cook.alreadyKnown == 2U) && moved.empty(),
                "its next cook, which lists the names they have, moves none");
}

/// Two models take each other's names, each with all it was cooked to.
void test_cooked_models_that_swapped_names() {
  const MountedHero hero{};
  const ct::AssetGuid boss = add_cooked_model(hero.mount, "boss");
  const bool walked = hero.ready && hero.mount.walk().ok;
  const ct::AssetId bossMesh =
      ct::asset_id_for_path(hero.mount.store.get(), "kit/boss.mesh");
  if (!walked || !hero.rename("hero", "aside") ||
      !hero.rename("boss", "hero") || !hero.rename("aside", "boss")) {
    g_tests.fail("two cooked models could be walked, then swap names");
    return;
  }
  const ct::MountRegistration again = hero.mount.walk();
  g_tests.check(again.ok && (again.relocated == 4U) &&
                    (again.registered == 0U) && (again.reidentified == 0U),
                "all that was cooked from either has moved");
  g_tests.check(is_at(cooked_record(hero.mount, hero.guid, "mesh"), hero.mesh,
                      "kit/boss.mesh") &&
                    is_at(cooked_record(hero.mount, boss, "mesh"), bossMesh,
                          "kit/hero.mesh"),
                "and each mesh is still its own model's");
}

/// Another model at the old name of one that was renamed with all of its cook.
void test_a_cooked_model_at_a_renamed_ones_old_name() {
  const MountedHero hero{};
  const bool renamed = hero.ready && hero.rename("hero", "tank");
  const ct::AssetGuid other = add_cooked_model(hero.mount, "hero");
  if (!renamed || !ct::asset_guid_is_valid(other)) {
    g_tests.fail("a cooked model could be renamed, and another put there");
    return;
  }
  const ct::MountRegistration again = hero.mount.walk();
  const ct::AssetMetadata *mesh = cooked_record(hero.mount, other, "mesh");
  g_tests.check(again.ok && (again.relocated == 2U) &&
                    (again.registered == 2U) && (again.reidentified == 0U) &&
                    is_at(cooked_record(hero.mount, hero.guid, "mesh"),
                          hero.mesh, "kit/tank.mesh"),
                "the renamed model's mesh keeps its record");
  g_tests.check((mesh != nullptr) && (mesh->assetId != hero.mesh) &&
                    (std::strcmp(mesh->filePath.data(), "kit/hero.mesh") == 0),
                "and the other's has one of its own");
}

/// The same when the model was renamed alone, and what it was cooked to is
/// replaced by what the other was.
void test_a_cook_over_a_renamed_models_files() {
  const MountedHero hero{};
  const fs::path &root = hero.mount.root;
  const bool renamed =
      hero.ready && move_with_sidecar(root / "hero.gltf", root / "tank.gltf");
  const ct::AssetGuid other = add_cooked_model(hero.mount, "hero");
  if (!renamed || !ct::asset_guid_is_valid(other)) {
    g_tests.fail("a model could be renamed, and another cooked there");
    return;
  }
  std::vector<ct::RelocatedAsset> moved{};
  const ct::MountRegistration again = hero.mount.walk(&moved);
  const ct::AssetMetadata *mesh = cooked_record(hero.mount, other, "mesh");
  g_tests.check(again.ok && (again.relocated == 0U) &&
                    (again.registered == 2U) && (again.reidentified == 0U) &&
                    (mesh != nullptr) && (mesh->assetId != hero.mesh) &&
                    (std::strcmp(mesh->filePath.data(), "kit/hero.mesh") == 0),
                "the other's mesh does not take the record of the one it "
                "replaced");
  g_tests.check(is_at(cooked_record(hero.mount, hero.guid, "mesh"), hero.mesh,
                      "kit/hero.mesh~") &&
                    says(move_of(moved, hero.mesh), "kit/hero.mesh",
                         "kit/hero.mesh~", true),
                "which makes way, since its model is still there");

  moved.clear();
  const std::string stamp = stamp_model(hero.mount, hero.guid, "tank");
  g_tests.check(write_file(root / "tank.mesh", "mesh") &&
                    write_file(root / "tank.walk.anim", "anim"),
                "that model can be cooked again");
  const ct::MountRegistration cook = ct::register_cook_outputs(
      hero.mount.store.get(), kPrefix, g_root, stamp.c_str(), &moved);
  g_tests.check(cook.ok && (cook.relocated == 2U) && (cook.registered == 0U) &&
                    is_at(cooked_record(hero.mount, hero.guid, "mesh"),
                          hero.mesh, "kit/tank.mesh") &&
                    is_at(cooked_record(hero.mount, hero.guid, "walk.anim"),
                          hero.walk, "kit/tank.walk.anim"),
                "and goes to what the next cook of that one makes");
}

/// The same when the first model was deleted, or moved to where nothing is
/// looked for: what named its mesh finds the one that has its place.
void test_a_cook_over_a_gone_models_files() {
  for (const char *to : {"", ".old/hero.gltf", "old~/hero.gltf"}) {
    const MountedHero hero{};
    const fs::path model = hero.mount.root / "hero.gltf";
    const bool gone =
        hero.ready &&
        ((to[0] == '\0') ? remove_with_sidecar(model)
                         : move_with_sidecar(model, hero.mount.root / to));
    const ct::AssetGuid other = add_cooked_model(hero.mount, "hero");
    if (!gone || !ct::asset_guid_is_valid(other)) {
      g_tests.fail("a model could be deleted, and another cooked there");
      return;
    }
    const ct::MountRegistration again = hero.mount.walk();
    g_tests.check(again.ok && (again.reidentified == 2U) &&
                      (again.registered == 0U) &&
                      is_at(cooked_record(hero.mount, other, "mesh"), hero.mesh,
                            "kit/hero.mesh"),
                  "a cook over the files of a model that is gone takes over "
                  "their records");
  }
}

} // namespace

int main() {
  g_root = "asset_catalog_renamed_cook_root";
  if (!engine::core::initialize_logging()) {
    g_tests.fail("start logging");
    return g_tests.finish("asset_catalog_renamed_cook_test");
  }
  test_outputs_renamed_with_their_source();
  test_cooked_models_that_swapped_names();
  test_a_cooked_model_at_a_renamed_ones_old_name();
  test_a_cook_over_a_renamed_models_files();
  test_a_cook_over_a_gone_models_files();
  engine::core::shutdown_logging();
  return g_tests.finish("asset_catalog_renamed_cook_test");
}

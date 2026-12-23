// Pins identification, the step that gives files copied into a project
// their identities (#1637): every authored file and folder without a
// sidecar gets one, and a second run changes nothing; what is hidden, no
// asset, a link or a cook's output gets none, listed by a stamp still or not,
// and a document that may be the output of an unfinished cook, or a file still
// being copied in, waits; a sidecar that will not read is left as it is, and
// listed when the caller asks; neither a failure nor a folder that cannot be
// read stops the rest;
// what it wrote is all that changed the folder, by the signature it reports;
// and a mesh cooked before it had a sidecar keeps its settings, which are
// nothing to the texture beside it or to another source of its name, renamed
// with its record or not.

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>

#include "../cook_fixture.h"
#include "../test_harness.h"
#include "../unreadable_folder.h"
#include "engine/content/asset_identification.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/content_signature.h"
#include "engine/content/document_mark.h"

namespace {

namespace ct = engine::content;
namespace fs = std::filesystem;

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "asset_identification_root";

bool write_file(const fs::path &path, const std::string &text) {
  std::error_code ec{};
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out << text;
  return out.good();
}

std::string read_file(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

/// Writes the stamp of a finished cook of `source` whose outputs, beside it,
/// are `names`.
bool write_stamp(const fs::path &path, const ct::AssetGuid &source,
                 std::initializer_list<const char *> names) {
  return write_file(path, engine::tests::asset_stamp_text(source, names));
}

fs::path sidecar_of(const fs::path &path) { return path.string() + ".meta"; }

bool has_sidecar(const fs::path &path) {
  std::error_code ec{};
  return fs::exists(sidecar_of(path), ec);
}

/// An empty folder to identify, gone when the test ends.
struct ContentFolder final {
  fs::path root{kRoot};

  ContentFolder() {
    clear();
    std::error_code ec{};
    fs::create_directories(root, ec);
  }
  ContentFolder(const ContentFolder &) = delete;
  ContentFolder &operator=(const ContentFolder &) = delete;
  ~ContentFolder() { clear(); }

  void clear() const {
    std::error_code ec{};
    fs::remove_all(root, ec);
  }

  /// The sidecar beside `relative`; one with a nil identity without one.
  ct::AssetSidecar sidecar(const char *relative) const {
    ct::AssetSidecar read{};
    return (ct::read_asset_sidecar((root / relative).string().c_str(), &read) ==
            ct::SidecarReadResult::Ok)
               ? read
               : ct::AssetSidecar{};
  }

  bool identified(const char *relative) const {
    return ct::asset_guid_is_valid(sidecar(relative).guid);
  }
};

void test_new_files_and_folders_get_an_identity() {
  const ContentFolder folder{};
  if (!write_file(folder.root / "props" / "crate.gltf", "{}") ||
      !write_file(folder.root / "props" / "wood" / "grain.png", "png") ||
      !write_file(folder.root / "theme.wav", "wav")) {
    g_tests.fail("files could be copied into a folder");
    return;
  }
  const std::optional<std::uint64_t> copied = ct::content_signature(kRoot);
  const ct::Identification first =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
  g_tests.check(copied.has_value() && (first.signature != 0U) &&
                    (ct::content_signature(kRoot) == *copied + first.signature),
                "the sidecars it wrote are all that changed the folder");
  g_tests.check(first.walked && first.failures.empty() &&
                    (first.created == 5U) && (first.alreadyIdentified == 0U),
                "three files and the two folders they came in are new");
  g_tests.check(
      folder.sidecar("props").folder && folder.sidecar("props/wood").folder &&
          folder.identified("props") && folder.identified("props/wood"),
      "each folder has a folder's identity");
  const ct::AssetGuid crate = folder.sidecar("props/crate.gltf").guid;
  const ct::AssetGuid grain = folder.sidecar("props/wood/grain.png").guid;
  const ct::AssetGuid theme = folder.sidecar("theme.wav").guid;
  g_tests.check(ct::asset_guid_is_valid(crate) &&
                    ct::asset_guid_is_valid(grain) &&
                    ct::asset_guid_is_valid(theme) && !(crate == grain) &&
                    !(grain == theme) && !(crate == theme),
                "each file has an identity of its own");

  const std::string before = read_file(sidecar_of(folder.root / "theme.wav"));
  for (const ct::ExistingSidecars existing :
       {ct::ExistingSidecars::Trust, ct::ExistingSidecars::Check}) {
    const ct::Identification again = ct::identify_assets(kRoot, existing);
    g_tests.check(
        again.walked && again.failures.empty() && (again.created == 0U) &&
            (again.alreadyIdentified == 5U) && (again.signature == 0U),
        "a second run finds nothing to do");
  }
  g_tests.check(!before.empty() && (read_file(sidecar_of(
                                        folder.root / "theme.wav")) == before),
                "and leaves a sidecar byte for byte");
}

void test_what_is_no_asset_gets_none() {
  const ContentFolder folder{};
  if (!write_file(folder.root / "notes.txt", "notes") ||
      !write_file(folder.root / "crate.mesh", "mesh") ||
      !write_file(folder.root / ".cache" / "coin.png", "png") ||
      !write_file(folder.root / "Samples~" / "coin.png", "png")) {
    g_tests.fail("files could be copied into a folder");
    return;
  }
  const ct::Identification result =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Check);
  g_tests.check(result.walked && result.failures.empty() &&
                    (result.created == 0U) && (result.skipped == 2U),
                "a text file and a cooked mesh are left out");
  g_tests.check(!has_sidecar(folder.root / "crate.mesh") &&
                    !has_sidecar(folder.root / ".cache") &&
                    !has_sidecar(folder.root / "Samples~") &&
                    !has_sidecar(folder.root / "Samples~" / "coin.png"),
                "and nothing is written for a hidden folder or in one");
}

/// What a link leads to is elsewhere, and may lead back here.
void test_a_link_gets_none() {
  const ContentFolder folder{};
  const fs::path elsewhere("asset_identification_elsewhere");
  std::error_code ec{};
  if (!write_file(elsewhere / "gem.png", "png")) {
    g_tests.fail("a folder outside the content could be written");
    return;
  }
  fs::create_directory_symlink(fs::absolute(elsewhere), folder.root / "shared",
                               ec);
  if (!ec) {
    fs::create_symlink(fs::absolute(elsewhere / "gem.png"),
                       folder.root / "gem.png", ec);
  }
  if (ec) {
    std::printf("links cannot be made here; the case is skipped\n");
  } else {
    const ct::Identification result =
        ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
    g_tests.check(result.walked && result.failures.empty() &&
                      (result.created == 0U) &&
                      !has_sidecar(folder.root / "shared") &&
                      !has_sidecar(folder.root / "gem.png") &&
                      !has_sidecar(elsewhere / "gem.png"),
                  "neither a link nor what it leads to is new content");
  }
  fs::remove_all(elsewhere, ec);
}

void test_a_cooks_output_gets_none() {
  const ContentFolder folder{};
  if (!write_file(folder.root / "crate.gltf", "{}") ||
      !write_file(folder.root / "crate.mesh", "mesh") ||
      !write_file(folder.root / "crate.prefab", "{}") ||
      !write_file(folder.root / "door.prefab", "{}") ||
      !write_stamp(folder.root / "crate.mesh.cookstamp",
                   ct::generate_asset_guid(), {"crate.mesh", "crate.prefab"})) {
    g_tests.fail("a cooked model could be copied into a folder");
    return;
  }
  const ct::Identification result =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
  g_tests.check(result.walked && result.failures.empty() &&
                    (result.created == 2U) && (result.awaitingCook == 0U),
                "the model and the author's own prefab are new");
  g_tests.check(folder.identified("crate.gltf") &&
                    folder.identified("door.prefab") &&
                    !has_sidecar(folder.root / "crate.prefab"),
                "the prefab the model's cook made keeps the identity that "
                "cook gave it");
}

void test_a_models_documents_wait_for_its_first_cook() {
  const ContentFolder folder{};
  if (!write_file(folder.root / "hero.glb", "glb") ||
      !write_file(folder.root / "hero.prefab", "{}") ||
      !write_file(folder.root / "hero.Red.mat", "{}") ||
      !write_file(folder.root / "hero.Red.Dark.mat", "{}") ||
      !write_file(folder.root / "hero.mat", "{}") ||
      !write_file(folder.root / "hero.old.prefab", "{}") ||
      !write_file(folder.root / "hero.Red.png", "png") ||
      !write_file(folder.root / "heroic.Red.mat", "{}")) {
    g_tests.fail("a model could be copied in without its stamp");
    return;
  }
  const ct::Identification before =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
  g_tests.check(before.walked && before.failures.empty() &&
                    (before.awaitingCook == 3U) && (before.created == 5U),
                "what the model's cook may have made waits for it");
  g_tests.check(!has_sidecar(folder.root / "hero.prefab") &&
                    !has_sidecar(folder.root / "hero.Red.mat") &&
                    !has_sidecar(folder.root / "hero.Red.Dark.mat"),
                "a prefab with the model's name, and a material with it "
                "before its own");
  g_tests.check(folder.identified("hero.glb") &&
                    folder.identified("hero.mat") &&
                    folder.identified("hero.old.prefab") &&
                    folder.identified("hero.Red.png") &&
                    folder.identified("heroic.Red.mat"),
                "and nothing a cook of it would not write");

  // The cook ran, and only one of the two materials is the model's.
  if (!write_stamp(folder.root / "hero.mesh.cookstamp",
                   folder.sidecar("hero.glb").guid,
                   {"hero.prefab", "hero.Red.mat"})) {
    g_tests.fail("the model's stamp could be written");
    return;
  }
  const ct::Identification after =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
  g_tests.check(after.walked && (after.awaitingCook == 0U) &&
                    (after.created == 1U) &&
                    folder.identified("hero.Red.Dark.mat"),
                "once a cook has finished, what its stamp does not name is "
                "the author's");
  g_tests.check(!has_sidecar(folder.root / "hero.prefab") &&
                    !has_sidecar(folder.root / "hero.Red.mat"),
                "and what it names is the model's");
}

void test_documents_wait_for_a_cook_under_way() {
  const ContentFolder folder{};
  // A cook under a name that is no model's, with a stamp of an earlier one.
  if (!write_stamp(folder.root / "hero_low.mesh.cookstamp",
                   ct::generate_asset_guid(), {"hero_low.prefab"}) ||
      !write_file(folder.root / "hero_low.mesh.cookjournal", "") ||
      !write_file(folder.root / "hero_low.prefab", "{}") ||
      !write_file(folder.root / "hero_low.Red.mat", "{}")) {
    g_tests.fail("a cook could be stopped part way");
    return;
  }
  const ct::Identification during =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Check);
  g_tests.check(during.walked && (during.awaitingCook == 1U) &&
                    (during.created == 0U) &&
                    !has_sidecar(folder.root / "hero_low.Red.mat"),
                "a material a cook wrote before its stamp waits for it");
  std::error_code ec{};
  fs::remove(folder.root / "hero_low.mesh.cookjournal", ec);
  const ct::Identification after =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Check);
  g_tests.check(!ec && after.walked && (after.awaitingCook == 0U) &&
                    (after.created == 1U) &&
                    folder.identified("hero_low.Red.mat") &&
                    !has_sidecar(folder.root / "hero_low.prefab"),
                "and is the author's when the finished cook does not name it");
}

/// A checkout may bring back the stamp of an earlier cook, which does not
/// list what the last one made.
void test_what_no_stamp_lists_any_more_gets_none() {
  const ContentFolder folder{};
  ct::AssetSidecar model{};
  model.guid = ct::generate_asset_guid();
  const std::string text = "{\n  \"roughness\": 0.5\n}\n";
  const std::optional<std::string> cooked = ct::marked_document(
      text, ct::document_origin({model.guid, "hero"}, "hero.Red.mat"));
  if (!cooked.has_value() || !write_file(folder.root / "hero.gltf", "{}") ||
      !ct::write_asset_sidecar((folder.root / "hero.gltf").string().c_str(),
                               model) ||
      !write_file(folder.root / "hero.mesh", "mesh") ||
      !write_file(folder.root / "hero.Red.mat", *cooked) ||
      !write_file(folder.root / "hero.Own.mat", text) ||
      !write_stamp(folder.root / "hero.mesh.cookstamp", model.guid,
                   {"hero.mesh"})) {
    g_tests.fail("a cooked model could be given the stamp of an earlier cook");
    return;
  }
  const ct::Identification result =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
  g_tests.check(result.walked && result.failures.empty() &&
                    (result.formerCook == 1U) && (result.awaitingCook == 0U) &&
                    (result.created == 1U),
                "one of two materials the stamp does not list is a cook's");
  g_tests.check(!has_sidecar(folder.root / "hero.Red.mat") &&
                    folder.identified("hero.Own.mat"),
                "and only its author's own gets an identity");
}

void test_a_sidecar_that_will_not_read_is_left() {
  const ContentFolder folder{};
  const fs::path broken = folder.root / "coin.png";
  if (!write_file(broken, "png") || !write_file(sidecar_of(broken), "{ bad") ||
      !write_file(folder.root / "gem.png", "png")) {
    g_tests.fail("a file with a broken sidecar could be copied in");
    return;
  }
  const ct::Identification checked =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Check);
  g_tests.check(checked.walked && (checked.failures.size() == 1U) &&
                    (fs::path(checked.failures[0].osPath) == broken) &&
                    (checked.failures[0].why[0] != '\0'),
                "a sidecar that will not read is listed when asked");
  g_tests.check((checked.created == 1U) && folder.identified("gem.png"),
                "and does not stop the file after it");
  const ct::Identification trusted =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
  g_tests.check(trusted.walked && trusted.failures.empty() &&
                    (trusted.alreadyIdentified == 2U),
                "a caller that reads them itself is not told twice");
  g_tests.check(read_file(sidecar_of(broken)) == "{ bad",
                "neither replaces it");
}

void test_a_sidecar_that_cannot_be_written_is_listed() {
  const ContentFolder folder{};
  // A folder holds the name its sidecar would have.
  std::error_code ec{};
  if (!write_file(folder.root / "coin.png", "png") ||
      !write_file(folder.root / "gem.png", "png") ||
      !fs::create_directories(sidecar_of(folder.root / "coin.png"), ec)) {
    g_tests.fail("a sidecar's name could be taken");
    return;
  }
  const ct::Identification result =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
  g_tests.check(
      result.walked && (result.failures.size() == 1U) &&
          (fs::path(result.failures[0].osPath) == (folder.root / "coin.png")),
      "the file whose sidecar cannot be written is listed");
  g_tests.check(folder.identified("gem.png"), "the next one gets its own");
}

void test_a_cooked_meshes_settings_are_kept() {
  const ContentFolder folder{};
  const std::string record =
      "{\"source\":\"hero.glb\",\"importSettings\":{\"meshIndex\":2,"
      "\"primitiveIndex\":1,\"scaleFactor\":0.5,\"upAxis\":2,"
      "\"generateNormals\":true}}";
  const std::string sections =
      "{\"source\":\"wall.gltf\",\"importSettings\":{\"meshIndex\":0,"
      "\"primitiveIndex\":0,\"scaleFactor\":1,\"upAxis\":1,"
      "\"generateNormals\":false,\"importAllPrimitives\":true,"
      "\"primitivesAsSections\":true}}";
  if (!write_file(folder.root / "hero.glb", "glb") ||
      !write_file(folder.root / "hero.gltf", "{}") ||
      !write_file(folder.root / "hero.png", "png") ||
      !write_file(folder.root / "hero.mesh.cookmeta", record) ||
      !write_file(folder.root / "wall.gltf", "{}") ||
      !write_file(folder.root / "wall.mesh.cookmeta", sections) ||
      !write_file(folder.root / "crate.glb", "glb")) {
    g_tests.fail("a cooked model could be copied into a folder");
    return;
  }
  const ct::Identification result =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Check);
  g_tests.check(result.walked && result.failures.empty() &&
                    (result.created == 5U),
                "the texture beside a cooked model gets its identity too");
  const ct::AssetSidecar hero = folder.sidecar("hero.glb");
  ct::MeshImportSettings cooked{};
  cooked.meshIndex = 2;
  cooked.primitiveIndex = 1;
  cooked.scaleFactor = 0.5F;
  cooked.upAxis = 2;
  cooked.generateNormals = true;
  cooked.importAllPrimitives = false;
  g_tests.check(hero.hasMeshImport && (hero.meshImport == cooked),
                "the model keeps the settings it was cooked with");
  g_tests.check(folder.identified("hero.png") &&
                    folder.identified("crate.glb") &&
                    !folder.sidecar("crate.glb").hasMeshImport,
                "a model never cooked has none of its own");
  g_tests.check(folder.identified("hero.gltf") &&
                    !folder.sidecar("hero.gltf").hasMeshImport,
                "nor has another source of the cooked one's name");
  const ct::AssetSidecar wall = folder.sidecar("wall.gltf");
  g_tests.check(wall.hasMeshImport && wall.meshImport.importAllPrimitives &&
                    wall.meshImport.primitivesAsSections,
                "a model cooked whole, its primitives as sections, stays so");
}

/// The two were renamed together, without the sidecar, and the record still has
/// the names they had, which another model has by now.
void test_a_renamed_meshes_settings_are_kept() {
  const ContentFolder folder{};
  const std::string record =
      "{\"source\":\"hero.gltf\",\"output\":\"hero.mesh\","
      "\"importSettings\":{\"meshIndex\":0,\"primitiveIndex\":0,"
      "\"scaleFactor\":0.25,\"upAxis\":1,\"generateNormals\":false}}";
  if (!write_file(folder.root / "tank.gltf", "{}") ||
      !write_file(folder.root / "tank.glb", "glb") ||
      !write_file(folder.root / "tank.mesh.cookmeta", record) ||
      !write_file(folder.root / "hero.gltf", "{}")) {
    g_tests.fail("a renamed model could be copied into a folder");
    return;
  }
  const ct::Identification result =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Check);
  const ct::AssetSidecar tank = folder.sidecar("tank.gltf");
  g_tests.check(result.walked && result.failures.empty() &&
                    (result.created == 3U) && tank.hasMeshImport &&
                    (tank.meshImport.scaleFactor == 0.25F),
                "a model renamed with its record keeps its settings");
  g_tests.check(folder.identified("tank.glb") &&
                    !folder.sidecar("tank.glb").hasMeshImport &&
                    folder.identified("hero.gltf") &&
                    !folder.sidecar("hero.gltf").hasMeshImport,
                "and neither another of its name nor one of its old name gets "
                "them");
}

/// A program that copies files in has the one it is at open to write, and may
/// bring that file's sidecar, and its folder's, after it.
void test_a_file_being_written_waits() {
  const ContentFolder folder{};
  const fs::path kit = folder.root / "kit";
  if (!write_file(folder.root / "gem.png", "png") ||
      !write_file(kit / "coin.png", "png") ||
      !write_file(kit / "deep" / "crate.gltf", "{}")) {
    g_tests.fail("a folder could be copied in part way");
    return;
  }
  std::ofstream copying(kit / "deep" / "hero.glb", std::ios::binary);
  copying << "the first half";
  copying.flush();
  const ct::Identification during =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
#if defined(_WIN32)
  g_tests.check(during.walked && during.failures.empty() &&
                    (during.beingWritten == 3U) && (during.created == 3U),
                "a file still being written waits, and so do the new folders "
                "it is in");
  g_tests.check(!has_sidecar(kit) && !has_sidecar(kit / "deep") &&
                    !has_sidecar(kit / "deep" / "hero.glb") &&
                    folder.identified("gem.png") &&
                    folder.identified("kit/coin.png") &&
                    folder.identified("kit/deep/crate.gltf"),
                "and nothing else does");
#else
  g_tests.check(during.walked && (during.beingWritten == 0U),
                "no other system says that a file is being written");
#endif
  copying << ", the second";
  copying.close();
  // The folder's own sidecar comes last, with the identity it had.
  ct::AssetSidecar own{};
  own.folder = true;
  own.guid = ct::generate_asset_guid();
  const bool written = ct::write_asset_sidecar(kit.string().c_str(), own);
  const ct::Identification after =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
  g_tests.check(written && after.walked && (after.beingWritten == 0U) &&
                    folder.identified("kit/deep/hero.glb") &&
                    folder.identified("kit/deep") &&
                    (folder.sidecar("kit").guid == own.guid),
                "once it is whole the rest is identified, and a sidecar that "
                "came along is kept");
}

void test_an_unreadable_folder_leaves_out_itself() {
  const ContentFolder folder{};
  const engine::tests::UnreadableFolder deep(folder.root, "gem.png");
  if (!deep.made) {
    std::printf("no folder is unreadable here; the case is skipped\n");
    return;
  }
  if (!write_file(folder.root / "coin.png", "png") ||
      !write_file(folder.root / "zoo" / "lion.png", "png")) {
    g_tests.fail("files could be written beside the folder");
    return;
  }
  const ct::Identification result =
      ct::identify_assets(kRoot, ct::ExistingSidecars::Trust);
  g_tests.check(result.walked && (result.unread.size() == 1U) &&
                    (fs::path(result.unread[0]) ==
                     (folder.root / fs::path(deep.relative))),
                "a folder that cannot be read is named");
  g_tests.check(folder.identified("coin.png") && folder.identified("zoo") &&
                    folder.identified("zoo/lion.png"),
                "and everything beside it is identified");
}

void test_a_folder_that_cannot_be_walked() {
  for (const char *root :
       {static_cast<const char *>(nullptr), "", "asset_identification_none"}) {
    const ct::Identification result =
        ct::identify_assets(root, ct::ExistingSidecars::Trust);
    const bool named = (root != nullptr) && (root[0] != '\0');
    g_tests.check(!result.walked && (result.created == 0U) &&
                      result.failures.empty() &&
                      (result.unread.size() == (named ? 1U : 0U)) &&
                      (!named || (result.unread[0] == root)),
                  "a folder that is not there is no walk, and is named");
  }
}

} // namespace

int main() {
  test_new_files_and_folders_get_an_identity();
  test_what_is_no_asset_gets_none();
  test_a_link_gets_none();
  test_a_cooks_output_gets_none();
  test_a_models_documents_wait_for_its_first_cook();
  test_documents_wait_for_a_cook_under_way();
  test_what_no_stamp_lists_any_more_gets_none();
  test_a_sidecar_that_will_not_read_is_left();
  test_a_sidecar_that_cannot_be_written_is_listed();
  test_a_cooked_meshes_settings_are_kept();
  test_a_renamed_meshes_settings_are_kept();
  test_a_file_being_written_waits();
  test_an_unreadable_folder_leaves_out_itself();
  test_a_folder_that_cannot_be_walked();
  return g_tests.finish("asset_identification_test");
}

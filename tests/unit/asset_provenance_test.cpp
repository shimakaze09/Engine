// Pins what the cook stamps of a project say of the files in it (#1637): the
// identity the source had whose cook wrote a stamp, and none for one that is
// not there or records none; every output of a stamp, however long that is;
// who made a material or prefab without a sidecar that no stamp lists: a cook
// that has not finished, one that has, by the mark it left, or its author,
// whichever names the model and its outputs have been given since; and whether
// any other cooked file no stamp lists may be of a cook that has not finished.

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "../cook_fixture.h"
#include "../test_harness.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/document_mark.h"
#include "engine/core/hash.h"

namespace {

namespace ct = engine::content;
namespace fs = std::filesystem;
using engine::tests::asset_stamp_text;

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "asset_provenance_root";
constexpr ct::DocumentMaker kAuthor = ct::DocumentMaker::Author;
constexpr ct::DocumentMaker kUnfinishedCook = ct::DocumentMaker::UnfinishedCook;
constexpr ct::DocumentMaker kFormerCook = ct::DocumentMaker::FormerCook;
constexpr const char *kDocument = "{\n  \"roughness\": 0.5\n}\n";

bool write_file(const fs::path &path, const std::string &text) {
  std::error_code ec{};
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out << text;
  return out.good();
}

std::string text_of(const ct::AssetGuid &guid) {
  char text[ct::kAssetGuidTextLength + 1U] = {};
  return ct::format_asset_guid(guid, text, sizeof(text)) ? std::string(text)
                                                         : std::string{};
}

/// An empty folder, gone when the test ends.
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

  bool put(const std::string &name, const std::string &text) const {
    return write_file(root / name, text);
  }

  /// Puts `name` there as the cook of `source` writes it, whose outputs are
  /// named after `base`.
  bool put_cooked(const std::string &name, const ct::AssetGuid &source,
                  const char *base) const {
    const std::optional<std::string> marked = ct::marked_document(
        kDocument, ct::document_origin(ct::DocumentSource{source, base}, name));
    return marked.has_value() && put(name, *marked);
  }

  /// Puts a model `name` there with an identity of its own, which is nil when
  /// that failed.
  ct::AssetGuid put_model(const std::string &name) const {
    ct::AssetSidecar sidecar{};
    sidecar.guid = ct::generate_asset_guid();
    return (put(name, "{}") &&
            ct::write_asset_sidecar((root / name).string().c_str(), sidecar))
               ? sidecar.guid
               : ct::kNilAssetGuid;
  }

  /// Gives every file that starts with `from` and a dot the name `to` there.
  bool rename_all(const std::string &from, const std::string &to) const {
    std::error_code ec{};
    std::vector<std::string> names{};
    for (const fs::directory_entry &file : fs::directory_iterator(root, ec)) {
      const std::string name = file.path().filename().string();
      if (name.starts_with(from + ".")) {
        names.push_back(name);
      }
    }
    for (const std::string &name : names) {
      fs::rename(root / name, root / (to + name.substr(from.size())), ec);
      if (ec) {
        return false;
      }
    }
    return !names.empty();
  }

  ct::DocumentMaker maker(const char *name) const {
    ct::ProvenanceIndex index{};
    g_tests.check(ct::build_provenance_index(kRoot, "", &index),
                  "the folder's stamps can be read");
    return ct::document_maker(index, kRoot, name);
  }

  bool awaits_cook(const char *name) const {
    ct::ProvenanceIndex index{};
    g_tests.check(ct::build_provenance_index(kRoot, "", &index),
                  "the folder's stamps can be read");
    return ct::output_awaits_cook(index, kRoot, name);
  }

  bool all_made_by(ct::DocumentMaker by,
                   std::initializer_list<const char *> names) const {
    for (const char *name : names) {
      if (maker(name) != by) {
        std::printf("not so: %s\n", name);
        return false;
      }
    }
    return true;
  }
};

/// A model hero.gltf and all its cook made, which its stamp lists: a mesh, a
/// prefab and the material Red.
ct::AssetGuid put_cooked_hero(const ContentFolder &folder) {
  const ct::AssetGuid hero = folder.put_model("hero.gltf");
  const bool cooked =
      folder.put("hero.mesh", "mesh") &&
      folder.put_cooked("hero.prefab", hero, "hero") &&
      folder.put_cooked("hero.Red.mat", hero, "hero") &&
      folder.put(
          "hero.mesh.cookstamp",
          asset_stamp_text(hero, {"hero.mesh", "hero.prefab", "hero.Red.mat"}));
  if (!cooked || !ct::asset_guid_is_valid(hero)) {
    g_tests.fail("a cooked model could be put in the folder");
  }
  return hero;
}

void test_the_source_of_a_stamp() {
  const ContentFolder folder{};
  const ct::AssetGuid guid = ct::generate_asset_guid();
  const std::string stamp = (folder.root / "stone.index.cookstamp").string();
  const std::string line = "SOURCE_GUID " + text_of(guid);
  // A surface's cook makes no asset, so its stamp has no ASSET line.
  for (const std::string &text :
       {"SCHEMA 5\n" + line + "\nOUTPUT 0000000000000001 stone.bin\n",
        "SCHEMA 5\r\n" + line + "\r\n", line}) {
    g_tests.check(write_file(stamp, text) &&
                      (ct::cook_stamp_source(stamp.c_str()) == guid),
                  "it is the identity on its line, whatever is around that");
  }
  for (const std::string &text :
       {std::string("SCHEMA 5\nOUTPUT 0000000000000001 stone.bin\n"),
        std::string("SCHEMA 5\nSOURCE_GUID nonsense\n"), std::string{}}) {
    g_tests.check(
        write_file(stamp, text) &&
            !ct::asset_guid_is_valid(ct::cook_stamp_source(stamp.c_str())),
        "a stamp without one has no source to name");
  }
  for (const char *path : {static_cast<const char *>(nullptr), "", kRoot,
                           "asset_provenance_none"}) {
    g_tests.check(!ct::asset_guid_is_valid(ct::cook_stamp_source(path)),
                  "nor has what is no stamp");
  }
}

/// A model of many parts has a stamp of any length. The lines that name them
/// here are such as the index does not read, but for the last.
void test_a_stamp_of_any_length_is_read() {
  const ContentFolder folder{};
  const ct::AssetGuid hero = ct::generate_asset_guid();
  std::string text = "SCHEMA 5\nSOURCE_GUID " + text_of(hero) + "\n";
  const std::string part =
      "OUTPUT 0000000000000001 " + std::string(200U, 'p') + ".mesh\n";
  while (text.size() < (3U * 1024U * 1024U)) {
    text += part;
  }
  text += std::string("ASSET ") +
          engine::core::hex_u64(ct::asset_local_id("mesh")).text +
          " hero.mesh\n";
  if (!folder.put("hero.mesh", "mesh") ||
      !folder.put("hero.mesh.cookstamp", text)) {
    g_tests.fail("a long stamp could be written");
    return;
  }
  const ct::AssetRef mesh{hero, ct::asset_local_id("mesh")};
  ct::ProvenanceIndex whole{};
  g_tests.check(ct::build_provenance_index(kRoot, "", &whole) &&
                    (ct::provenance_for_output(whole, "hero.mesh") == mesh),
                "a walk of the folder finds what its last line lists");
  ct::ProvenanceIndex one{};
  g_tests.check(ct::index_cook_stamp(
                    (folder.root / "hero.mesh.cookstamp").string().c_str(),
                    kRoot, "", &one) &&
                    (ct::provenance_for_output(one, "hero.mesh") == mesh),
                "and so does a look at that stamp alone");
}

void test_a_first_cook_has_yet_to_finish() {
  const ContentFolder folder{};
  if (!folder.put("hero.glb", "glb") ||
      !folder.put("hero.Red.mat", kDocument)) {
    g_tests.fail("a model could be put in the folder");
    return;
  }
  g_tests.check(
      folder.all_made_by(kUnfinishedCook,
                         {"hero.prefab", "hero.Red.mat", "hero.Red.Dark.mat"}),
      "what the model's cook may write is nobody's until it has");
  g_tests.check(folder.all_made_by(kAuthor, {"hero.mat", "hero.old.prefab",
                                             "heroic.Red.mat", "hero.Red.png",
                                             "hero.glb", "crate.prefab"}),
                "and nothing else is");
  g_tests.check(folder.awaits_cook("hero.mesh") &&
                    folder.awaits_cook("hero.walk.anim") &&
                    folder.awaits_cook("hero.Run.Fast.anim"),
                "nor is a mesh or a clip named after it yet");
  g_tests.check(!folder.awaits_cook("crate.mesh") &&
                    !folder.awaits_cook("heroic.mesh"),
                "but one named after no model waits for nothing");
  g_tests.check(folder.put("hero.mesh.cookstamp", "") &&
                    folder.all_made_by(kUnfinishedCook, {"hero.Red.mat"}),
                "a stamp that lists nothing is no finished cook");
}

void test_a_finished_cook_leaves_a_mark() {
  const ContentFolder folder{};
  const ct::AssetGuid hero = put_cooked_hero(folder);
  // A checkout put the stamp back that an earlier cook wrote.
  const bool older = folder.put("hero.mesh.cookstamp",
                                asset_stamp_text(hero, {"hero.mesh"})) &&
                     folder.put("hero.Own.mat", kDocument);
  g_tests.check(
      older && folder.all_made_by(kFormerCook, {"hero.Red.mat", "hero.prefab"}),
      "a document it wrote is a cook's without a stamp that lists it");
  g_tests.check(folder.all_made_by(kAuthor, {"hero.Own.mat"}),
                "and one it did not write is its author's");
  g_tests.check(folder.put("hero.Red.mat", kDocument) &&
                    folder.all_made_by(kAuthor, {"hero.Red.mat"}),
                "as is one its author has changed since");
  g_tests.check(!folder.awaits_cook("hero.walk.anim"),
                "a clip it left behind waits for nothing");
  g_tests.check(folder.put("hero.mesh.cookjournal", "") &&
                    folder.all_made_by(kUnfinishedCook,
                                       {"hero.Red.mat", "hero.Own.mat"}) &&
                    folder.awaits_cook("hero.walk.anim"),
                "while another cook runs, nothing tells what is its own");
}

/// A file manager renames a model with all that lies beside it, or alone.
void test_a_renamed_models_documents() {
  {
    const ContentFolder folder{};
    static_cast<void>(put_cooked_hero(folder));
    g_tests.check(folder.rename_all("hero", "knight") &&
                      folder.all_made_by(kUnfinishedCook,
                                         {"knight.prefab", "knight.Red.mat"}),
                  "of a set renamed whole, whose stamp lists the former names, "
                  "the next cook says what it still makes");
    g_tests.check(folder.awaits_cook("knight.mesh"), "its mesh among them");
  }
  const ContentFolder folder{};
  const ct::AssetGuid hero = put_cooked_hero(folder);
  std::error_code ec{};
  for (const char *suffix : {".gltf", ".gltf.meta"}) {
    if (!ec) {
      fs::rename(folder.root / (std::string("hero") + suffix),
                 folder.root / (std::string("knight") + suffix), ec);
    }
  }
  g_tests.check(!ec && folder.put_cooked("hero.Blue.mat", hero, "hero") &&
                    folder.put("hero.Own.mat", kDocument) &&
                    folder.all_made_by(kFormerCook, {"hero.Blue.mat"}) &&
                    folder.all_made_by(kAuthor, {"hero.Own.mat"}),
                "a model renamed alone is still known to have made what is "
                "named after its mesh");
  g_tests.check(!folder.awaits_cook("knight.walk.anim") &&
                    !folder.awaits_cook("hero.walk.anim"),
                "and has no cook to finish under either name");
  g_tests.check(folder.put("knight.Own.mat", kDocument) &&
                    folder.all_made_by(kAuthor, {"knight.Own.mat"}),
                "and what is named after it now is its author's");
}

/// Two models that differ in their suffix cook to one name, and only the
/// first of them does.
void test_two_models_of_one_name() {
  const ContentFolder folder{};
  const ct::AssetGuid hero = put_cooked_hero(folder);
  const ct::AssetGuid other = folder.put_model("hero.glb");
  g_tests.check(ct::asset_guid_is_valid(other) &&
                    folder.put("hero.Own.mat", kDocument) &&
                    folder.put_cooked("hero.Blue.mat", hero, "hero") &&
                    folder.all_made_by(kAuthor, {"hero.Own.mat"}) &&
                    folder.all_made_by(kFormerCook, {"hero.Blue.mat"}),
                "the one that is not cooked makes nothing wait");
}

void test_what_has_no_maker_to_name() {
  const ContentFolder folder{};
  static_cast<void>(put_cooked_hero(folder));
  const ct::ProvenanceIndex empty{};
  g_tests.check(
      (ct::document_maker(empty, kRoot, nullptr) == kAuthor) &&
          (ct::document_maker(empty, nullptr, "hero.prefab") == kAuthor) &&
          (ct::document_maker(empty, kRoot, "") == kAuthor) &&
          (ct::document_maker(empty, kRoot, "hero.mesh") == kAuthor) &&
          (ct::document_maker(empty, kRoot, ".mat") == kAuthor),
      "only a material or a prefab of a folder has a maker to ask "
      "for");
  g_tests.check(!ct::output_awaits_cook(empty, kRoot, nullptr) &&
                    !ct::output_awaits_cook(empty, nullptr, "hero.mesh") &&
                    !ct::output_awaits_cook(empty, kRoot, ""),
                "nor does nothing wait for a cook");
  g_tests.check(ct::document_maker(empty, kRoot, "hero.prefab") ==
                    kUnfinishedCook,
                "an index built before the cook finished says it has not");
}

} // namespace

int main() {
  test_the_source_of_a_stamp();
  test_a_stamp_of_any_length_is_read();
  test_a_first_cook_has_yet_to_finish();
  test_a_finished_cook_leaves_a_mark();
  test_a_renamed_models_documents();
  test_two_models_of_one_name();
  test_what_has_no_maker_to_name();
  return g_tests.finish("asset_provenance_test");
}

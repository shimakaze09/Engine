// Pins what the cook stamps of a project say of the files in it (#1637): the
// identity the source had whose cook wrote a stamp, and none for one that is
// not there or records none; every output of a stamp, however long that is, by
// where it is now when the set was renamed, two that swapped names included,
// and one of which a file was left out or an asset of its own had a name, but
// not of a copy of one, which one in another folder is when the model of that
// identity lies beside the other (#1649); who made a material or prefab
// without a sidecar that no stamp lists: a cook that has not finished, one that
// has, by the mark it left, or its author, whichever names the model and its
// outputs have been given since; and whether any other cooked file no stamp
// lists may be of a cook that has not finished.

#include <algorithm>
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
#include "../model_files.h"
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

  /// Gives every file named after `from` the name `to` there.
  bool rename_all(const char *from, const char *to) const {
    return engine::tests::rename_files_named_after(root, from, to);
  }

  /// The folder's stamps, read.
  ct::ProvenanceIndex index() const {
    ct::ProvenanceIndex index{};
    g_tests.check(ct::build_provenance_index(kRoot, "assets", &index),
                  "the folder's stamps can be read");
    return index;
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

/// Whether `index` holds, of the files named after `stem`, those with the
/// sub-names `subNames` as what `source` was cooked to, and `renamed` as told.
bool holds(const ct::ProvenanceIndex &index, const std::string &stem,
           const ct::AssetGuid &source, bool renamed,
           std::initializer_list<const char *> subNames) {
  const std::string start = stem + ".";
  const auto count =
      std::count_if(index.entries.begin(), index.entries.end(),
                    [&start](const ct::ProvenanceIndex::Entry &entry) {
                      return entry.relativePath.starts_with(start);
                    });
  for (const char *subName : subNames) {
    const ct::ProvenanceIndex::Entry *entry =
        ct::find_provenance_entry(index, (start + subName).c_str());
    if ((entry == nullptr) || (entry->renamed != renamed) ||
        !(entry->ref == ct::AssetRef{source, ct::asset_local_id(subName)})) {
      std::printf("not so: %s%s\n", start.c_str(), subName);
      return false;
    }
  }
  return static_cast<std::size_t>(count) == subNames.size();
}

/// A file manager or a script renames a model with all that lies beside it,
/// whose stamp goes on listing the former names.
void test_a_set_renamed_whole() {
  const ContentFolder folder{};
  const ct::AssetGuid hero = put_cooked_hero(folder);
  g_tests.check(
      holds(folder.index(), "hero", hero, false, {"mesh", "prefab", "Red.mat"}),
      "a set is what its stamp lists");
  g_tests.check(folder.rename_all("hero", "knight"),
                "every file could be renamed");
  g_tests.check(holds(folder.index(), "knight", hero, true,
                      {"mesh", "prefab", "Red.mat"}) &&
                    holds(folder.index(), "hero", hero, false, {}),
                "renamed, each of its files is what it was, and known to have "
                "another name");
  ct::ProvenanceIndex one{};
  g_tests.check(
      ct::index_cook_stamp(
          (folder.root / "knight.mesh.cookstamp").string().c_str(), kRoot, "",
          &one) &&
          holds(one, "knight", hero, true, {"mesh", "prefab", "Red.mat"}),
      "for a look at that stamp alone too");
  g_tests.check(folder.put_cooked("hero.prefab", hero, "hero") &&
                    holds(folder.index(), "hero", hero, false, {}),
                "and a file with the former name is none of them");
}

/// Both sets are where the other's stamp says its own is.
void test_two_sets_that_swapped_names() {
  const ContentFolder folder{};
  const ct::AssetGuid hero = put_cooked_hero(folder);
  const ct::AssetGuid boss = folder.put_model("boss.gltf");
  g_tests.check(folder.put("boss.mesh", "another mesh") &&
                    folder.put("boss.mesh.cookstamp",
                               asset_stamp_text(boss, {"boss.mesh"})) &&
                    folder.rename_all("hero", "between") &&
                    folder.rename_all("boss", "hero") &&
                    folder.rename_all("between", "boss"),
                "two sets could swap names");
  const ct::ProvenanceIndex index = folder.index();
  g_tests.check(
      holds(index, "boss", hero, true, {"mesh", "prefab", "Red.mat"}) &&
          holds(index, "hero", boss, true, {"mesh"}),
      "each file is still its own source's");
}

/// An identity has one home, so a copy of a set is not the source's while the
/// set itself is there.
void test_a_copy_of_a_set() {
  const ContentFolder folder{};
  const ct::AssetGuid hero = put_cooked_hero(folder);
  g_tests.check(
      engine::tests::copy_files_named_after(folder.root, "hero", "twin") &&
          folder.put("hero.mesh - Copy.cookstamp",
                     asset_stamp_text(hero, {"hero.mesh"})),
      "a set could be copied");
  g_tests.check(holds(folder.index(), "hero", hero, false,
                      {"mesh", "prefab", "Red.mat"}) &&
                    holds(folder.index(), "twin", hero, true, {}),
                "the source has the one its cook wrote, and once");
  std::error_code ec{};
  fs::remove(folder.root / "hero.mesh.cookstamp", ec);
  g_tests.check(!ec && holds(folder.index(), "twin", hero, true,
                             {"mesh", "prefab", "Red.mat"}),
                "and the copy once that one is gone");
}

/// Moves all that `root` holds into its folder `into`, and copies that to its
/// folder `to`.
bool move_and_copy(const fs::path &root, const char *into, const char *to) {
  std::error_code ec{};
  const fs::path outside(std::string(kRoot) + "_outside");
  fs::remove_all(outside, ec);
  fs::rename(root, outside, ec);
  fs::create_directories(root, ec);
  fs::rename(outside, root / into, ec);
  if (ec) {
    return false;
  }
  fs::copy(root / into, root / to, fs::copy_options::recursive, ec);
  return !ec;
}

/// A folder copied with all that is in it. Until the copied model has an
/// identity of its own, nothing tells the two sets apart.
void test_a_set_copied_with_its_folder() {
  const ContentFolder folder{};
  const ct::AssetGuid hero = put_cooked_hero(folder);
  const auto whole = [&hero](const ct::ProvenanceIndex &index, const char *stem,
                             bool renamed) {
    return holds(index, stem, hero, renamed, {"mesh", "prefab", "Red.mat"});
  };
  g_tests.check(move_and_copy(folder.root, "kit", "a kit") &&
                    whole(folder.index(), "kit/hero", false) &&
                    whole(folder.index(), "a kit/hero", false),
                "two sets beside a model of their identity each are both");
  const ct::AssetGuid own = ct::generate_asset_guid();
  g_tests.check(
      ct::replace_asset_sidecar_guid(
          (folder.root / "a kit" / "hero.gltf").string().c_str(), own) &&
          whole(folder.index(), "kit/hero", false) &&
          holds(folder.index(), "a kit/hero", hero, false, {}),
      "once the copy's model has its own, the set beside it is a copy");
  g_tests.check(
      engine::tests::rename_files_named_after(folder.root / "kit", "hero",
                                              "knight") &&
          whole(folder.index(), "kit/knight", true) &&
          holds(folder.index(), "a kit/hero", hero, false, {}),
      "also when the source's was renamed since and the copy was not");
  // The model went elsewhere without what it was cooked to.
  std::error_code ec{};
  fs::create_directory(folder.root / "art", ec);
  for (const char *file : {"knight.gltf", "knight.gltf.meta"}) {
    fs::rename(folder.root / "kit" / file, folder.root / "art" / file, ec);
  }
  g_tests.check(!ec && whole(folder.index(), "a kit/hero", false) &&
                    holds(folder.index(), "kit/knight", hero, true, {}),
                "and with the model beside neither, their names tell again");
}

/// The names a rename needs may be taken, and it may leave something out.
void test_a_set_renamed_in_part() {
  const ContentFolder folder{};
  const ct::AssetGuid hero = put_cooked_hero(folder);
  std::error_code ec{};
  fs::remove(folder.root / "hero.prefab", ec);
  g_tests.check(
      !ec && folder.rename_all("hero", "knight") &&
          folder.put("knight.prefab", kDocument) &&
          folder.put("knight.prefab.meta", "{}") &&
          holds(folder.index(), "knight", hero, true, {"mesh", "Red.mat"}),
      "an asset of its own is not one of the set for having a name "
      "the set would have given its own");
  fs::rename(folder.root / "knight.Red.mat", folder.root / "hero.Red.mat", ec);
  g_tests.check(!ec && holds(folder.index(), "knight", hero, true, {"mesh"}) &&
                    holds(folder.index(), "hero", hero, true, {"Red.mat"}),
                "and a file under its former name still is");
}

/// Cooked by hand to a second name, a source has two sets, each with assets of
/// its own.
void test_a_second_set() {
  const ContentFolder folder{};
  const ct::AssetGuid hero = put_cooked_hero(folder);
  g_tests.check(folder.put("hero.low.mesh", "coarse mesh") &&
                    folder.put("hero.low.mesh.cookstamp",
                               asset_stamp_text(hero, {"hero.low.mesh"})) &&
                    folder.rename_all("hero", "knight"),
                "both sets of a source could be renamed");
  g_tests.check(holds(folder.index(), "knight", hero, true,
                      {"mesh", "prefab", "Red.mat", "low.mesh"}),
                "each file of either is what it was");
  g_tests.check(
      folder.put("knight.mesh.cookstamp",
                 asset_stamp_text(
                     hero, {"knight.mesh", "knight.prefab", "knight.Red.mat"})),
      "the source could be cooked again");
  const ct::ProvenanceIndex index = folder.index();
  const ct::ProvenanceIndex::Entry *low =
      ct::find_provenance_entry(index, "knight.low.mesh");
  g_tests.check(
      (low != nullptr) && low->renamed &&
          (low->ref == ct::AssetRef{hero, ct::asset_local_id("low.mesh")}) &&
          (index.entries.size() == 4U),
      "and the one that was not is no copy of the one that was");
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
    const ct::AssetGuid hero = put_cooked_hero(folder);
    g_tests.check(folder.rename_all("hero", "knight") &&
                      folder.put_cooked("knight.Blue.mat", hero, "knight") &&
                      folder.put("knight.Own.mat", kDocument) &&
                      folder.all_made_by(kFormerCook, {"knight.Blue.mat"}) &&
                      folder.all_made_by(kAuthor, {"knight.Own.mat"}),
                  "renamed with its set, a model has made what carries its "
                  "mark");
    g_tests.check(!folder.awaits_cook("knight.walk.anim"),
                  "and its cook is none that has yet to finish");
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
  test_a_set_renamed_whole();
  test_two_sets_that_swapped_names();
  test_a_copy_of_a_set();
  test_a_set_copied_with_its_folder();
  test_a_set_renamed_in_part();
  test_a_second_set();
  test_a_first_cook_has_yet_to_finish();
  test_a_finished_cook_leaves_a_mark();
  test_a_renamed_models_documents();
  test_two_models_of_one_name();
  test_what_has_no_maker_to_name();
  return g_tests.finish("asset_provenance_test");
}

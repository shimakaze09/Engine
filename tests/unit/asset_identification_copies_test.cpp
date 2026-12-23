// Pins what identification does with a file or folder that was copied together
// with its sidecar (#1649), over a folder taken in again and again with the
// record of what was there the last time: each copy is given an identity of
// its own and nothing else in its sidecar changes, while the original stays as
// it is, byte for byte; one put over another asset gets back what that one
// had; one that moved keeps its own; where nothing was known before, nothing
// is given another; a copy still being written, one whose sidecar cannot be
// changed and one of an asset that cannot be looked at are left, and found
// again the next time; what a copied model was cooked to waits for its own
// cook; and what is told of the folder's signature is exact.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "../cook_fixture.h"
#include "../test_harness.h"
#include "../unreadable_folder.h"
#include "engine/content/asset_identification.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/content_signature.h"
#include "engine/content/known_identities.h"

namespace {

namespace ct = engine::content;
namespace fs = std::filesystem;

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "asset_identification_copies_root";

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

fs::path sidecar_of(const fs::path &path) { return path.string() + ".meta"; }

/// Every file below `folder` by its path from there, and what is in it.
std::map<std::string, std::string> files_in(const fs::path &folder) {
  std::map<std::string, std::string> files{};
  std::error_code ec{};
  for (const fs::directory_entry &entry :
       fs::recursive_directory_iterator(folder, ec)) {
    if (entry.is_regular_file(ec)) {
      files[entry.path().lexically_relative(folder).generic_string()] =
          read_file(entry.path());
    }
  }
  return files;
}

/// Copies the file `from` and its sidecar to `to`, over what is there.
bool copy_with_sidecar(const fs::path &from, const fs::path &to) {
  std::error_code ec{};
  fs::create_directories(to.parent_path(), ec);
  return fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec) &&
         fs::copy_file(sidecar_of(from), sidecar_of(to),
                       fs::copy_options::overwrite_existing, ec);
}

/// Copies the folder `from` and all that is in it to `to`.
bool copy_folder(const fs::path &from, const fs::path &to) {
  std::error_code ec{};
  fs::copy(from, to, fs::copy_options::recursive, ec);
  return !ec;
}

/// A sidecar's text with `guid` in it, laid out as another program did.
std::string foreign_sidecar(const ct::AssetGuid &guid) {
  char text[ct::kAssetGuidTextLength + 1U] = {};
  static_cast<void>(ct::format_asset_guid(guid, text, sizeof(text)));
  return std::string("{\"later\": [1,\n2], \"labels\": [\"gold\"], ") +
         "\"guid\": \"" + text +
         "\", \"importSettings\": {\"wrap\": \"clamp\"}, "
         "\"schemaVersion\": 1}";
}

/// "<copy> of <original>" for each copy identification told, in its order.
std::string copies_in(const ct::Identification &result) {
  std::string text{};
  for (const ct::IdentifiedCopy &copy : result.copies) {
    text += (text.empty() ? "" : "; ") + copy.path + " of " + copy.original;
  }
  return text;
}

void check_copies(const ct::Identification &result, const char *expected,
                  const char *what) {
  const std::string copies = copies_in(result);
  if (copies != expected) {
    std::printf("told \"%s\", not \"%s\"\n", copies.c_str(), expected);
  }
  g_tests.check(result.walked && (copies == expected), what);
}

/// An empty asset folder, and what was known of it when it was last taken in.
/// It is gone when the test ends.
struct Project final {
  fs::path root{kRoot};
  ct::KnownIdentities known{};

  Project() {
    clear();
    std::error_code ec{};
    fs::create_directories(root, ec);
  }
  Project(const Project &) = delete;
  Project &operator=(const Project &) = delete;
  ~Project() { clear(); }

  void clear() const {
    std::error_code ec{};
    fs::remove_all(root, ec);
  }

  ct::Identification take_in() {
    return ct::identify_assets(kRoot, ct::ExistingSidecars::Trust, &known);
  }

  ct::AssetGuid guid(const std::string &relative) const {
    return ct::asset_sidecar_guid((root / relative).string().c_str());
  }

  /// Whether `relative` has an identity, and it is the one `other` has.
  bool shares(const char *relative, const char *other) const {
    const ct::AssetGuid own = guid(relative);
    return ct::asset_guid_is_valid(own) && (own == guid(other));
  }

  /// Whether what is known are `count` identities, no two the same, each the
  /// one its sidecar holds.
  bool knows_all_apart(std::size_t count) const {
    std::vector<ct::AssetGuid> guids{};
    for (const ct::KnownIdentity &identity : known) {
      if (!ct::asset_guid_is_valid(identity.guid) ||
          !(guid(identity.path) == identity.guid)) {
        return false;
      }
      guids.push_back(identity.guid);
    }
    std::sort(guids.begin(), guids.end(), ct::asset_guid_precedes);
    const auto twice = std::adjacent_find(
        guids.begin(), guids.end(),
        [](const ct::AssetGuid &a, const ct::AssetGuid &b) { return a == b; });
    return (guids.size() == count) && (twice == guids.end());
  }
};

void test_a_copied_folder() {
  Project project{};
  const fs::path kit = project.root / "kit";
  const ct::AssetGuid coin = ct::generate_asset_guid();
  if (!write_file(kit / "coin.gltf", "{}") ||
      !write_file(kit / "coin.png", "png") ||
      !write_file(sidecar_of(kit / "coin.png"), foreign_sidecar(coin)) ||
      !write_file(kit / "deep" / "gem.png", "gem")) {
    g_tests.fail("files could be copied into a folder");
    return;
  }
  const ct::Identification first = project.take_in();
  check_copies(first, "", "files that are new are copies of nothing");
  g_tests.check((first.created == 4U) && project.knows_all_apart(5U),
                "and all have an identity that is known from now on");

  // The sidecar of the folder itself lies beside it, and stays there.
  const std::map<std::string, std::string> originals = files_in(kit);
  const fs::path copy = project.root / "kit - Copy";
  g_tests.check(copy_folder(kit, copy), "the folder can be copied");
  const std::optional<std::uint64_t> copied = ct::content_signature(kRoot);
  const ct::Identification second = project.take_in();
  check_copies(second,
               "kit - Copy/coin.gltf of kit/coin.gltf; "
               "kit - Copy/coin.png of kit/coin.png; "
               "kit - Copy/deep of kit/deep; "
               "kit - Copy/deep/gem.png of kit/deep/gem.png",
               "all that came with an identity is told, and of what");
  g_tests.check(second.failures.empty() && (second.created == 1U) &&
                    (second.alreadyIdentified == 9U) &&
                    project.knows_all_apart(10U),
                "each has one of its own then, the folder itself a new one");
  g_tests.check(files_in(kit) == originals,
                "what was copied is as it was, byte for byte");
  std::map<std::string, std::string> copies = files_in(copy);
  g_tests.check((copies["coin.png.meta"] ==
                 foreign_sidecar(project.guid("kit - Copy/coin.png"))) &&
                    (copies["coin.png"] == "png") &&
                    (copies["deep/gem.png"] == "gem") &&
                    (copies.size() == originals.size()),
                "and of a copy only its identity is another");
  g_tests.check(copied.has_value() && (ct::content_signature(kRoot) ==
                                       *copied + second.signature),
                "the sidecars it wrote and changed are all that changed");

  const ct::KnownIdentities known = project.known;
  const ct::Identification third = project.take_in();
  check_copies(third, "", "the next time they are copies no more");
  g_tests.check((third.created == 0U) && (third.signature == 0U) &&
                    (project.known == known),
                "and nothing is left to do");
}

void test_nothing_known_before() {
  Project project{};
  const fs::path coin = project.root / "a" / "coin.png";
  if (!write_file(coin, "png") || !project.take_in().walked ||
      !copy_with_sidecar(coin, project.root / "b" / "coin.png")) {
    g_tests.fail("a file could be copied with its sidecar");
    return;
  }
  check_copies(ct::identify_assets(kRoot, ct::ExistingSidecars::Trust), "",
               "without a record no copy is told");
  project.known.clear();
  check_copies(project.take_in(), "",
               "nor with one that knows neither of the two");
  g_tests.check(project.shares("b/coin.png", "a/coin.png"),
                "and both keep the identity, whose it is being unknown");
  g_tests.check(copy_with_sidecar(coin, project.root / "c" / "coin.png"),
                "a third can be made");
  check_copies(project.take_in(), "c/coin.png of a/coin.png",
               "which is a copy, both being known by now");
  g_tests.check(project.shares("b/coin.png", "a/coin.png") &&
                    !project.shares("c/coin.png", "a/coin.png"),
                "and the only one to be given another");
}

/// The sidecars of two files that were written at one moment, as a checkout
/// does, have one size and one time, and a program that copies may keep it.
void test_a_copy_put_over_another() {
  Project project{};
  const fs::path coin = project.root / "a" / "coin.png";
  const fs::path gem = project.root / "b" / "gem.png";
  if (!write_file(coin, "a coin") || !write_file(gem, "another picture") ||
      !project.take_in().walked) {
    g_tests.fail("two files could be taken in");
    return;
  }
  std::error_code ec{};
  const fs::file_time_type moment = fs::last_write_time(sidecar_of(coin), ec);
  fs::last_write_time(sidecar_of(gem), moment, ec);
  check_copies(project.take_in(), "", "two files of their own");
  const ct::AssetGuid first = project.guid("a/coin.png");
  const ct::AssetGuid second = project.guid("b/gem.png");
  const std::string sidecar = read_file(sidecar_of(gem));
  g_tests.check(!ec && copy_with_sidecar(coin, gem) &&
                    project.shares("b/gem.png", "a/coin.png"),
                "one can be copied over the other, sidecar and all");
  fs::last_write_time(sidecar_of(gem), moment, ec);
  check_copies(project.take_in(), "b/gem.png of a/coin.png",
               "the one that was replaced is a copy now");
  g_tests.check(!ec && (project.guid("b/gem.png") == second) &&
                    (project.guid("a/coin.png") == first) &&
                    (read_file(sidecar_of(gem)) == sidecar) &&
                    (read_file(gem) == "a coin"),
                "with the identity it had, so what uses it still does");
}

void test_moved_and_copied() {
  Project project{};
  const fs::path art = project.root / "art";
  if (!write_file(project.root / "kit" / "coin.png", "png") ||
      !project.take_in().walked ||
      !copy_with_sidecar(project.root / "kit" / "coin.png", art / "gold.png")) {
    g_tests.fail("a file could be taken in and copied");
    return;
  }
  const ct::AssetGuid coin = project.guid("kit/coin.png");
  std::error_code ec{};
  fs::remove_all(project.root / "kit", ec);
  check_copies(project.take_in(), "", "a file that moved is no copy");
  g_tests.check(!ec && (project.guid("art/gold.png") == coin),
                "and keeps its identity");
  g_tests.check(copy_with_sidecar(art / "gold.png", art / "gold - Copy.png") &&
                    copy_with_sidecar(art / "gold.png", art / "silver.png"),
                "it can be copied twice");
  fs::remove(art / "gold.png", ec);
  fs::remove(sidecar_of(art / "gold.png"), ec);
  check_copies(project.take_in(), "art/gold - Copy.png of art/silver.png",
               "of what is left when it is gone, one is where it went");
  g_tests.check(!ec && (project.guid("art/silver.png") == coin),
                "and has its identity");
}

/// Takes the right to change the sidecar of `path` away, or gives it back:
/// that to the file on Windows, where no other can take the place of one that
/// is read-only, and that to its folder elsewhere.
void lock_sidecar(const fs::path &path, bool locked) {
  const fs::perms write =
      fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
#if defined(_WIN32)
  const fs::path what = sidecar_of(path);
#else
  const fs::path what = path.parent_path();
#endif
  std::error_code ec{};
  fs::permissions(what, write,
                  locked ? fs::perm_options::remove : fs::perm_options::add,
                  ec);
}

void test_a_sidecar_that_cannot_be_changed() {
  Project project{};
  const fs::path coin = project.root / "a" / "coin.png";
  const fs::path copy = project.root / "b" / "coin.png";
  if (!write_file(coin, "png") || !write_file(copy, "another") ||
      !project.take_in().walked) {
    g_tests.fail("two files could be taken in");
    return;
  }
  const ct::AssetGuid former = project.guid("b/coin.png");
  g_tests.check(copy_with_sidecar(coin, copy),
                "one can be copied over the other");
  lock_sidecar(copy, true);
  const bool locked = !ct::replace_asset_sidecar_guid(
      copy.string().c_str(), project.guid("a/coin.png"));
  const ct::Identification refused = project.take_in();
  lock_sidecar(copy, false);
  if (!locked) {
    std::printf("this user may write anything; the case is skipped\n");
    return;
  }
  check_copies(refused, "", "a copy that cannot be changed is not told as one");
  g_tests.check((refused.failures.size() == 1U) &&
                    (fs::path(refused.failures[0].osPath) == copy) &&
                    project.shares("b/coin.png", "a/coin.png"),
                "but listed, with the identity it came with");
  check_copies(project.take_in(), "b/coin.png of a/coin.png",
               "and told the next time, when it can be");
  g_tests.check(project.guid("b/coin.png") == former,
                "with the identity its path had before all this");
}

/// A program that copies a folder has the file it is at open to write.
void test_a_copy_being_written() {
  Project project{};
  const fs::path kit = project.root / "kit";
  const fs::path pack = project.root / "pack";
  if (!write_file(kit / "coin.png", "png") ||
      !write_file(kit / "gem.png", "gem") || !project.take_in().walked ||
      !copy_folder(kit, pack)) {
    g_tests.fail("a folder could be taken in and copied");
    return;
  }
  std::ofstream copying(pack / "gem.png", std::ios::binary);
  copying << "half a gem";
  copying.flush();
  const ct::Identification during = project.take_in();
#if defined(_WIN32)
  check_copies(during, "pack/coin.png of kit/coin.png",
               "of a folder still being copied what is whole is told");
  g_tests.check((during.beingWritten == 2U) && during.failures.empty() &&
                    project.shares("pack/gem.png", "kit/gem.png"),
                "and what is not waits, with its folder");
  copying << ", and the rest";
  copying.close();
  check_copies(project.take_in(), "pack/gem.png of kit/gem.png",
               "until it is whole too");
#else
  check_copies(during,
               "pack/coin.png of kit/coin.png; pack/gem.png of kit/gem.png",
               "no other system says that a file is being written");
  copying.close();
#endif
  g_tests.check(project.knows_all_apart(6U), "then each has its own");
}

void test_an_original_that_does_not_read() {
  Project project{};
  const fs::path coin = project.root / "a" / "coin.png";
  if (!write_file(coin, "png") || !project.take_in().walked ||
      !copy_with_sidecar(coin, project.root / "b" / "coin.png")) {
    g_tests.fail("a file could be taken in and copied");
    return;
  }
  const std::string sidecar = read_file(sidecar_of(coin));
  const ct::AssetGuid guid = project.guid("a/coin.png");
  g_tests.check(write_file(sidecar_of(coin), "{ half a merge"),
                "what it was copied of can be broken");
  for (int time = 0; time < 2; ++time) {
    check_copies(project.take_in(), "",
                 "while that does not read nothing is told of the copy");
    g_tests.check((project.guid("b/coin.png") == guid) &&
                      (read_file(sidecar_of(coin)) == "{ half a merge"),
                  "and both are left as they are");
  }
  g_tests.check(write_file(sidecar_of(coin), sidecar), "it can be repaired");
  check_copies(project.take_in(), "b/coin.png of a/coin.png",
               "and the copy is one as soon as it reads again");
  g_tests.check(project.guid("a/coin.png") == guid,
                "of the asset that has kept its identity");
}

void test_an_original_nobody_can_look_at() {
  Project project{};
  const engine::tests::UnreadableFolder deep(project.root, "gem.png");
  if (!deep.made) {
    std::printf("no folder is unreadable here; the case is skipped\n");
    return;
  }
  const ct::AssetGuid gem = ct::generate_asset_guid();
  const fs::path copy = project.root / "a" / "gem.png";
  project.known = {ct::KnownIdentity{deep.relative + "/gem.png", gem, 1U}};
  if (!write_file(copy, "gem") ||
      !write_file(sidecar_of(copy), foreign_sidecar(gem))) {
    g_tests.fail("a file could be written beside the folder");
    return;
  }
  check_copies(project.take_in(), "",
               "what may have come out of a folder that cannot be read is no "
               "copy yet");
  g_tests.check(
      (project.guid("a/gem.png") == gem) &&
          (ct::find_known_identity(project.known, deep.relative + "/gem.png") !=
           nullptr) &&
          (ct::find_known_identity(project.known, "a/gem.png") == nullptr),
      "and what was known of that folder still is");
}

void test_a_root_that_is_gone() {
  ct::KnownIdentities known = {
      ct::KnownIdentity{"a/coin.png", ct::generate_asset_guid(), 1U}};
  const ct::KnownIdentities before = known;
  const ct::Identification result =
      ct::identify_assets("asset_identification_copies_nowhere",
                          ct::ExistingSidecars::Trust, &known);
  g_tests.check(!result.walked && result.copies.empty() && (known == before),
                "a folder that is not there leaves what is known of it");
}

/// The stamp and what it lists say the original's identity in both folders.
void test_a_copied_model_and_its_cook() {
  Project project{};
  const fs::path kit = project.root / "kit";
  const ct::AssetGuid hero = ct::generate_asset_guid();
  if (!write_file(kit / "hero.gltf", "{}") ||
      !write_file(sidecar_of(kit / "hero.gltf"), foreign_sidecar(hero)) ||
      !write_file(kit / "hero.mesh", "mesh") ||
      !write_file(kit / "hero.prefab", "{}") ||
      !write_file(kit / "hero.Red.mat", "{}") ||
      !write_file(kit / "hero.mesh.cookstamp",
                  engine::tests::asset_stamp_text(
                      hero, {"hero.mesh", "hero.prefab", "hero.Red.mat"}))) {
    g_tests.fail("a cooked model could be written");
    return;
  }
  const ct::Identification first = project.take_in();
  g_tests.check((first.created == 1U) && (first.awaitingCook == 0U),
                "of a cooked model only its folder is new");
  g_tests.check(copy_folder(kit, project.root / "pack"),
                "the folder can be copied");
  const ct::Identification second = project.take_in();
  check_copies(second, "pack/hero.gltf of kit/hero.gltf",
               "of all in it only the model is told as a copy");
  std::error_code ec{};
  g_tests.check(
      (second.created == 1U) && (second.awaitingCook == 2U) &&
          !fs::exists(sidecar_of(project.root / "pack" / "hero.prefab"), ec) &&
          !fs::exists(sidecar_of(project.root / "pack" / "hero.Red.mat"), ec),
      "and its prefab and material wait for the cook it is to have");
}

} // namespace

int main() {
  test_a_copied_folder();
  test_nothing_known_before();
  test_a_copy_put_over_another();
  test_moved_and_copied();
  test_a_sidecar_that_cannot_be_changed();
  test_a_copy_being_written();
  test_an_original_that_does_not_read();
  test_an_original_nobody_can_look_at();
  test_a_root_that_is_gone();
  test_a_copied_model_and_its_cook();
  return g_tests.finish("asset identification of copies tests");
}

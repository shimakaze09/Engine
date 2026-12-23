// Pins the signatures the editor compares to learn that files changed while
// its author was in another program (#1637). A folder's is the same while
// nothing changed and for a copy made in another order, another for every
// kind of change an author can make there, the same for what is hidden,
// nothing for a folder that is not there, and one for a folder with another
// in it that cannot be read; whoever writes a file knows what it adds. A
// file's, and that of one folder's files of one kind, change with those files
// and nothing else. Those of a cook tell what it read from what it made, and
// change with every file that its stamp says it had to do with, one that was
// not there included (#150).

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>

#include "../test_harness.h"
#include "../unreadable_folder.h"
#include "engine/content/content_signature.h"

namespace {

namespace ct = engine::content;
namespace fs = std::filesystem;

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "content_signature_root";
constexpr const char *kCopy = "content_signature_copy";

/// How long after the test's first file one was written: every other file
/// is given that file's time, so only what a test changes tells two folders
/// apart.
using Later = std::chrono::seconds;

bool write_file(const fs::path &path, const char *text,
                Later later = Later(0)) {
  // The first file of the run sets the time, whatever the clock says.
  static fs::file_time_type first{};
  std::error_code ec{};
  fs::create_directories(path.parent_path(), ec);
  {
    std::ofstream out(path, std::ios::binary);
    out << text;
    if (!out.good()) {
      return false;
    }
  }
  if (first == fs::file_time_type{}) {
    first = fs::last_write_time(path, ec);
  }
  if (!ec) {
    fs::last_write_time(path, first + later, ec);
  }
  return !ec;
}

void clear() {
  std::error_code ec{};
  fs::remove_all(kRoot, ec);
  fs::remove_all(kCopy, ec);
}

void test_the_same_folder_has_the_same_signature() {
  const std::optional<std::uint64_t> first = ct::content_signature(kRoot);
  g_tests.check(first.has_value() && (ct::content_signature(kRoot) == first),
                "a folder nothing changed in keeps its signature");
  g_tests.check(ct::content_signature("./content_signature_root/") == first,
                "however the folder itself is spelled");
  g_tests.check(
      write_file(fs::path(kCopy) / "theme.wav", "wav") &&
          write_file(fs::path(kCopy) / "props" / "crate.gltf", "{}") &&
          (ct::content_signature(kCopy) == first),
      "a folder that holds the same, made in another order, has it "
      "too");
}

/// Checks that `change`, made in the folder, changes its signature, and
/// that it has the old one again once `undo` took the change back.
template <typename Change, typename Undo>
void check_told_apart(const char *name, Change &&change, Undo &&undo) {
  const std::optional<std::uint64_t> before = ct::content_signature(kRoot);
  const bool changed = change();
  const std::optional<std::uint64_t> after = ct::content_signature(kRoot);
  g_tests.check(before.has_value() && changed && after.has_value() &&
                    (after != before),
                name);
  g_tests.check(undo() && (ct::content_signature(kRoot) == before),
                "and taking that back brings back the signature");
}

bool rename_file(const fs::path &from, const fs::path &to) {
  std::error_code ec{};
  fs::rename(from, to, ec);
  return !ec;
}

bool remove_file(const fs::path &path) {
  std::error_code ec{};
  return fs::remove(path, ec) && !ec;
}

bool make_folder(const fs::path &path) {
  std::error_code ec{};
  return fs::create_directory(path, ec) && !ec;
}

void test_every_change_shows() {
  const fs::path root(kRoot);
  const fs::path crate = root / "props" / "crate.gltf";
  check_told_apart(
      "a new file changes the signature",
      [&] { return write_file(root / "coin.png", "png"); },
      [&] { return remove_file(root / "coin.png"); });
  check_told_apart(
      "a new empty folder does", [&] { return make_folder(root / "art"); },
      [&] { return remove_file(root / "art"); });
  check_told_apart(
      "a sidecar does",
      [&] { return write_file(root / "theme.wav.meta", "{}"); },
      [&] { return remove_file(root / "theme.wav.meta"); });
  check_told_apart(
      "a renamed file does",
      [&] { return rename_file(crate, root / "props" / "box.gltf"); },
      [&] { return rename_file(root / "props" / "box.gltf", crate); });
  check_told_apart(
      "a file of another size does", [&] { return write_file(crate, "{ }"); },
      [&] { return write_file(crate, "{}"); });
  check_told_apart(
      "a file saved again at the same size does",
      [&] { return write_file(crate, "[]", Later(2)); },
      [&] { return write_file(crate, "{}"); });
}

void test_what_one_file_adds() {
  const fs::path root(kRoot);
  const std::optional<std::uint64_t> before = ct::content_signature(kRoot);
  for (const char *file : {"coin.png", "props/crate.gltf.meta"}) {
    g_tests.check(before.has_value() &&
                      write_file(root / file, "new", Later(3)) &&
                      (ct::content_signature(kRoot) ==
                       *before + ct::content_signature_part(kRoot, file)) &&
                      remove_file(root / file),
                  "a folder's signature grows by a new file's part");
  }
  g_tests.check((ct::content_signature_part(nullptr, "coin.png") == 0U) &&
                    (ct::content_signature_part(kRoot, nullptr) == 0U),
                "without a folder or a file there is none");
}

void test_what_is_hidden_does_not_show() {
  const fs::path root(kRoot);
  const std::optional<std::uint64_t> before = ct::content_signature(kRoot);
  g_tests.check(write_file(root / ".thumbnails" / "coin.png", "png") &&
                    write_file(root / "Samples~" / "coin.png", "png") &&
                    before.has_value() &&
                    (ct::content_signature(kRoot) == before),
                "a picture the engine keeps, or a hidden folder, changes "
                "nothing");
}

void test_one_file() {
  const fs::path theme = fs::path(kRoot) / "theme.wav";
  const std::string path = theme.string();
  const std::uint64_t before = ct::file_signature(path.c_str());
  g_tests.check((before != 0U) && (ct::file_signature(path.c_str()) == before),
                "a file nothing wrote keeps its signature");
  g_tests.check(write_file(theme, "vaw", Later(2)) &&
                    (ct::file_signature(path.c_str()) != before),
                "one written again has another");
  g_tests.check(write_file(theme, "wave") &&
                    (ct::file_signature(path.c_str()) != before),
                "so has one of another size");
  const std::string none = (fs::path(kRoot) / "none.wav").string();
  g_tests.check(
      (ct::file_signature(none.c_str()) == ct::file_signature(none.c_str())) &&
          (ct::file_signature(none.c_str()) != before) &&
          write_file(theme, "wav") &&
          (ct::file_signature(path.c_str()) == before),
      "a file that is not there has one that stays the same");
}

bool is_header(const char *filename) {
  return std::strstr(filename, ".sh") != nullptr;
}

void test_the_files_of_one_folder() {
  const fs::path shaders = fs::path(kRoot) / "shaders";
  const std::string folder = shaders.string();
  const auto now = [&folder] {
    return ct::folder_files_signature(folder.c_str(), &is_header);
  };
  g_tests.check(now() == 0U, "a folder that is not there has none");
  g_tests.check(write_file(shaders / "toon.surface", "{}") && (now() == 0U),
                "nor has one with no such file");
  g_tests.check(write_file(shaders / "light.sh", "a") && (now() != 0U),
                "a file that counts gives it one");
  const std::uint64_t one = now();
  g_tests.check(write_file(shaders / "toon.surface", "{ }", Later(2)) &&
                    write_file(shaders / "more" / "deep.sh", "a") &&
                    (now() == one),
                "a file that does not, or one in a folder below, changes "
                "nothing");
  g_tests.check(write_file(shaders / "fog.sh", "a") && (now() != one),
                "another one does");
  g_tests.check(remove_file(shaders / "fog.sh") && (now() == one) &&
                    write_file(shaders / "light.sh", "b", Later(2)) &&
                    (now() != one),
                "and so does writing it again");
  g_tests.check((ct::folder_files_signature(nullptr, &is_header) == 0U) &&
                    (ct::folder_files_signature(folder.c_str(), nullptr) == 0U),
                "without a folder or a kind there is none");
}

constexpr const char *kMesh = "content_signature_root/kit/crate.mesh";

/// Writes what the cook of kit/crate.gltf left: it read a buffer, an image of
/// another folder and one that was missing, made a mesh, its hull and its
/// picture, and kept from making a material where another asset is.
bool write_cook() {
  const fs::path kit = fs::path(kRoot) / "kit";
  return write_file(kit / "crate.mesh.cookstamp",
                    "SCHEMA 5\n"
                    "DEP_HASH 0123456789abcdef crate.bin\n"
                    "DEP_HASH 0123456789abcdef ../art/wood.png\r\n"
                    "DEP_HASH 0000000000000000 later.png\n"
                    "OUTPUT 0123456789abcdef crate.mesh\n"
                    "OUTPUT 0123456789abcdef crate.mesh.hull\n"
                    "OUTPUT 0123456789abcdef .thumbnails/crate.mesh.png\n"
                    "ASSET 0123456789abcdef crate.mesh\n"
                    "BLOCKED 11111111-2222-33ff-4444-555566667777 "
                    "crate.Oak.mat\n"
                    "LATER 0123456789abcdef other.txt\n") &&
         write_file(kit / "crate.gltf", "{}") &&
         write_file(kit / "crate.bin", "bin") &&
         write_file(fs::path(kRoot) / "art" / "wood.png", "png") &&
         write_file(kit / "crate.mesh", "mesh") &&
         write_file(kit / "crate.mesh.hull", "hull") &&
         write_file(kit / ".thumbnails" / "crate.mesh.png", "png") &&
         write_file(kit / "crate.Oak.mat", "{}") &&
         write_file(kit / "crate.Oak.mat.meta", "{}") &&
         write_file(kit / "other.txt", "other");
}

enum class Shows { Nowhere, Read, Made };

/// Checks which of the cook's numbers a change of the file at `relative` in the
/// project shows in, and that both are back once it was taken back.
void check_shows(const char *relative, Shows expected, const char *name) {
  const fs::path file = fs::path(kRoot) / relative;
  std::error_code ec{};
  const bool there = fs::exists(file, ec);
  const ct::CookedFiles before = ct::cooked_files_signature(kMesh);
  const fs::path aside = fs::path(kRoot) / "aside";
  g_tests.check((!there || rename_file(file, aside)) &&
                    write_file(file, "another size"),
                "the file could be written");
  const ct::CookedFiles after = ct::cooked_files_signature(kMesh);
  g_tests.check(((after.read != before.read) == (expected == Shows::Read)) &&
                    ((after.made != before.made) == (expected == Shows::Made)),
                name);
  g_tests.check(remove_file(file) && (!there || rename_file(aside, file)),
                "it could be put back");
  const ct::CookedFiles back = ct::cooked_files_signature(kMesh);
  g_tests.check((back.read == before.read) && (back.made == before.made),
                "and then both numbers are what they were");
}

void test_the_files_of_a_cook() {
  g_tests.check(write_cook(), "a cook could be written");
  check_shows("kit/crate.bin", Shows::Read, "a file it read shows");
  check_shows("art/wood.png", Shows::Read, "one of another folder does");
  check_shows("kit/later.png", Shows::Read, "one that was missing does");
  check_shows("kit/crate.mesh", Shows::Made, "what it made shows apart");
  check_shows("kit/crate.mesh.hull", Shows::Made, "every file of it");
  check_shows("kit/.thumbnails/crate.mesh.png", Shows::Made, "the picture too");
  check_shows("kit/crate.mesh.cookjournal", Shows::Made,
              "a cook that was cut short does");
  check_shows("kit/crate.Oak.mat", Shows::Made,
              "so does what kept it from making a file");
  check_shows("kit/crate.Oak.mat.meta", Shows::Made,
              "and the identity of that");
  check_shows("kit/crate.gltf", Shows::Nowhere,
              "the source itself is not among them");
  check_shows("kit/other.txt", Shows::Nowhere,
              "nor is what a line of no known kind names");
}

void test_a_cook_by_its_path() {
  const ct::CookedFiles cook = ct::cooked_files_signature(kMesh);
  const ct::CookedFiles spelled =
      ct::cooked_files_signature("./content_signature_root/art/../kit/"
                                 "crate.mesh");
  g_tests.check((spelled.read == cook.read) && (spelled.made == cook.made),
                "a cook's numbers do not go by how its folder is spelled");
  const fs::path wood = fs::path(kRoot) / "art" / "wood.png";
  const fs::path bin = fs::path(kRoot) / "kit" / "crate.bin";
  const fs::path aside = fs::path(kRoot) / "aside";
  g_tests.check(write_file(wood, "wood", Later(4)), "a file it read changes");
  const std::uint64_t changed = ct::cooked_files_signature(kMesh).read;
  g_tests.check(rename_file(wood, aside) && rename_file(bin, wood) &&
                    rename_file(aside, bin) &&
                    (ct::cooked_files_signature(kMesh).read != changed),
                "two of them that change places show");
  g_tests.check(write_file(wood, "png") && write_file(bin, "bin") &&
                    (ct::cooked_files_signature(kMesh).read == cook.read),
                "until they are as they were");
}

void test_without_a_cook() {
  const ct::CookedFiles none = ct::cooked_files_signature(
      (fs::path(kRoot) / "kit" / "none.mesh").string().c_str());
  g_tests.check((none.read == 0U) && (none.made != 0U),
                "a cook without a stamp read nothing that is known");
  g_tests.check(
      write_file(fs::path(kRoot) / "kit" / "none.mesh.cookstamp",
                 "SCHEMA 5\n") &&
          (ct::cooked_files_signature(
               (fs::path(kRoot) / "kit" / "none.mesh").string().c_str())
               .made != none.made),
      "and shows once it has one");
  const ct::CookedFiles nowhere = ct::cooked_files_signature("");
  const ct::CookedFiles null = ct::cooked_files_signature(nullptr);
  g_tests.check((nowhere.read == 0U) && (nowhere.made == 0U) &&
                    (null.read == 0U) && (null.made == 0U),
                "without a path there are none");
}

void test_an_unreadable_folder_is_left_out() {
  const engine::tests::UnreadableFolder deep(kRoot, "gem.png");
  if (!deep.made) {
    return; // the system has none
  }
  const std::optional<std::uint64_t> before = ct::content_signature(kRoot);
  const fs::path coin = fs::path(kRoot) / "coin.png";
  g_tests.check(before.has_value() && write_file(coin, "png") &&
                    (ct::content_signature(kRoot) != before) &&
                    remove_file(coin) &&
                    (ct::content_signature(kRoot) == before),
                "a folder with one in it that cannot be read still shows "
                "every change beside that one");
}

void test_a_folder_that_is_not_there() {
  g_tests.check(
      !ct::content_signature(nullptr).has_value() &&
          !ct::content_signature("").has_value() &&
          !ct::content_signature("content_signature_none").has_value(),
      "a folder that is not there has no signature");
}

} // namespace

int main() {
  clear();
  if (!write_file(fs::path(kRoot) / "props" / "crate.gltf", "{}") ||
      !write_file(fs::path(kRoot) / "theme.wav", "wav")) {
    g_tests.fail("a folder could be written");
    return g_tests.finish("content_signature_test");
  }
  test_the_same_folder_has_the_same_signature();
  test_every_change_shows();
  test_what_one_file_adds();
  test_what_is_hidden_does_not_show();
  test_one_file();
  test_the_files_of_one_folder();
  test_the_files_of_a_cook();
  test_a_cook_by_its_path();
  test_without_a_cook();
  test_an_unreadable_folder_is_left_out();
  test_a_folder_that_is_not_there();
  clear();
  return g_tests.finish("content_signature_test");
}

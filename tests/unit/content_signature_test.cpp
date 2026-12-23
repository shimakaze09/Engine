// Pins the signatures the editor compares to learn that files changed while
// its author was in another program (#1637). A folder's is the same while
// nothing changed and for a copy made in another order, another for every
// kind of change an author can make there, the same for what is hidden,
// nothing for a folder that is not there, and one for a folder with another
// in it that cannot be read; whoever writes a file knows what it adds. A
// file's, and that of one folder's files of one kind, change with those files
// and nothing else.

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
  test_an_unreadable_folder_is_left_out();
  test_a_folder_that_is_not_there();
  clear();
  return g_tests.finish("content_signature_test");
}

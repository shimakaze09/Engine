// Pins the walk every look through a project's content takes (#1637): each
// file and folder is met once with its path from the root, a folder before
// what is in it; a folder the visitor declines is not entered; and each
// folder that cannot be read leaves out only what is in it and is named, so
// one path the system will not take does not hide the rest of a project.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include "../test_harness.h"
#include "engine/content/content_walk.h"

namespace {

namespace ct = engine::content;
namespace fs = std::filesystem;

engine::tests::TestContext g_tests;

constexpr const char *kRoot = "content_walk_root";

bool write_file(const char *relative) {
  const fs::path path = fs::path(kRoot) / relative;
  std::error_code ec{};
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out << relative;
  return out.good();
}

/// Where `path` is in `met`; its size when it is not.
std::size_t place_of(const std::vector<std::string> &met, const char *path) {
  return static_cast<std::size_t>(std::find(met.begin(), met.end(), path) -
                                  met.begin());
}

void test_everything_is_met_once() {
  std::vector<std::string> met{};
  std::vector<std::string> folders{};
  const ct::UnreadFolders unread =
      ct::walk_content(kRoot, [&](const ct::WalkedPath &path) {
        met.push_back(path.relative);
        if (path.folder) {
          folders.push_back(path.relative);
        }
        return path.relative != "b/closed";
      });
  std::vector<std::string> sorted = met;
  std::sort(sorted.begin(), sorted.end());
  g_tests.check(
      unread.empty() &&
          (sorted == std::vector<std::string>{"a", "a/one.txt", "b", "b/closed",
                                              "b/deep", "b/deep/two.txt",
                                              "three.txt"}),
      "each file and folder is met once, by its path from the root, "
      "and none in a folder the visitor declined");
  std::sort(folders.begin(), folders.end());
  g_tests.check(folders ==
                    std::vector<std::string>{"a", "b", "b/closed", "b/deep"},
                "each is told as the file or folder it is");
  g_tests.check((place_of(met, "b") < place_of(met, "b/deep")) &&
                    (place_of(met, "b/deep") < place_of(met, "b/deep/two.txt")),
                "and a folder before what is in it");
}

/// Two folders that are deleted between being met and being read.
void test_a_folder_that_cannot_be_read() {
  std::vector<std::string> met{};
  ct::UnreadFolders unread =
      ct::walk_content(kRoot, [&](const ct::WalkedPath &path) {
        met.push_back(path.relative);
        if ((path.relative == "b/deep") || (path.relative == "b/closed")) {
          std::error_code ec{};
          fs::remove_all(path.entry.path(), ec);
        }
        return true;
      });
  std::sort(unread.begin(), unread.end());
  g_tests.check(unread == ct::UnreadFolders{"b/closed", "b/deep"},
                "a walk names every folder it could not read");
  std::sort(met.begin(), met.end());
  g_tests.check(met == std::vector<std::string>{"a", "a/one.txt", "b",
                                                "b/closed", "b/deep",
                                                "three.txt"},
                "and still meets everything that is in no such folder");
}

void test_what_is_in_an_unread_folder() {
  const ct::UnreadFolders unread{"b/deep", "c"};
  g_tests.check(ct::is_in_unread_folder(unread, "b/deep/two.txt") &&
                    ct::is_in_unread_folder(unread, "b/deep/more/three.txt") &&
                    ct::is_in_unread_folder(unread, "c/four.txt"),
                "what lies in an unread folder, however deep, is in one");
  g_tests.check(!ct::is_in_unread_folder(unread, "b/deep") &&
                    !ct::is_in_unread_folder(unread, "b/deeper/two.txt") &&
                    !ct::is_in_unread_folder(unread, "b/two.txt") &&
                    !ct::is_in_unread_folder({}, "b/deep/two.txt"),
                "the folder itself, one whose name only begins alike and "
                "what lies beside it are not");
  g_tests.check(!ct::read_no_root(unread) && ct::read_no_root({"c", ""}) &&
                    ct::is_in_unread_folder({""}, "b/two.txt"),
                "and everything is in an unread root");
}

void test_a_root_that_is_not_there() {
  std::size_t met = 0U;
  const ct::UnreadFolders unread =
      ct::walk_content("content_walk_none", [&met](const ct::WalkedPath &) {
        ++met;
        return true;
      });
  g_tests.check(ct::read_no_root(unread) && (unread.size() == 1U) &&
                    (met == 0U),
                "a root that is not there is said, as the root itself");
}

} // namespace

int main() {
  std::error_code ec{};
  fs::remove_all(kRoot, ec);
  if (!write_file("a/one.txt") || !write_file("b/deep/two.txt") ||
      !write_file("b/closed/hidden.txt") || !write_file("three.txt")) {
    g_tests.fail("a folder could be written");
    return g_tests.finish("content_walk_test");
  }
  test_everything_is_met_once();
  test_a_folder_that_cannot_be_read();
  test_what_is_in_an_unread_folder();
  test_a_root_that_is_not_there();
  fs::remove_all(kRoot, ec);
  return g_tests.finish("content_walk_test");
}

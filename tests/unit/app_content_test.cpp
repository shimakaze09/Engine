// Checks how an application finds the directories it ships with: the macOS
// bundle parent is derived from the resource directory alone, and the
// lookups return a directory, or a file, beside the executable, refuse
// paths they cannot hold whole, and never return one that does not exist
// or is of the other kind.

#include "engine/core/app_content.h"
#include "engine/core/platform.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>

using engine::core::app_bundle_parent_dir;
using engine::core::find_app_content_dir;
using engine::core::find_app_content_file;

namespace {

int g_failures = 0;

void expect(bool condition, const char *what) noexcept {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
  }
}

/// True when app_bundle_parent_dir maps `appDir` to `expected`.
bool parent_is(const char *appDir, const char *expected) noexcept {
  char out[256] = {'x'};
  return app_bundle_parent_dir(appDir, out, sizeof(out)) &&
         (std::strcmp(out, expected) == 0);
}

/// True when app_bundle_parent_dir refuses `appDir` and leaves `out` empty.
bool parent_refused(const char *appDir) noexcept {
  char out[256] = {'x'};
  return !app_bundle_parent_dir(appDir, out, sizeof(out)) && (out[0] == '\0');
}

void check_bundle_parent() noexcept {
  expect(parent_is("/Users/a/build/engine_player.app/Contents/Resources",
                   "/Users/a/build"),
         "a bundle's resources map to the directory holding the bundle");
  expect(parent_is("/Users/a/build/engine_player.app/Contents/Resources/",
                   "/Users/a/build"),
         "a trailing slash on the resource directory is accepted");
  expect(parent_is("/Game.app/Contents/Resources", "/"),
         "a bundle at the root is held by the root");
  expect(parent_refused("/Users/a/build"), "a plain directory is no bundle");
  expect(parent_refused("/Users/a/build/Contents/Resources"),
         "resources outside an .app are no bundle");
  expect(parent_refused("/Users/a/.app/Contents/Resources"),
         "a bundle needs a name before .app");
  expect(parent_refused("Game.app/Contents/Resources"),
         "a relative resource directory names no parent");
  expect(parent_refused("/a/Game.app/Contents/Resources/x"),
         "a directory inside the resources is not the resource directory");
  expect(parent_refused(""), "an empty directory is no bundle");
  expect(parent_refused(nullptr), "no directory is no bundle");
  expect(!app_bundle_parent_dir("/a/Game.app/Contents/Resources", nullptr, 8U),
         "no output buffer is refused");
}

void check_bundle_parent_capacity() noexcept {
  // "/build" is six characters, so it fits seven bytes and not six.
  const char *appDir = "/build/Game.app/Contents/Resources";
  char exact[7] = {};
  expect(app_bundle_parent_dir(appDir, exact, sizeof(exact)) &&
             (std::strcmp(exact, "/build") == 0),
         "a parent that fits exactly is written whole");
  char shortBy1[6] = {'x'};
  expect(!app_bundle_parent_dir(appDir, shortBy1, sizeof(shortBy1)) &&
             (shortBy1[0] == '\0'),
         "a parent one byte too long is refused, never truncated");
}

void check_finds_content_beside_executable() noexcept {
  char appDir[1024] = {};
  if (!engine::core::platform_get_app_dir(appDir, sizeof(appDir))) {
    expect(false, "the test knows its own directory");
    return;
  }
  const std::filesystem::path probe =
      std::filesystem::path(appDir) / "app_content_test_probe" / "nested";
  std::error_code ec{};
  std::filesystem::create_directories(probe, ec);
  expect(!ec, "the probe directory can be made beside the test");

  char found[1024] = {};
  expect(find_app_content_dir("app_content_test_probe/nested", found,
                              sizeof(found)),
         "a directory beside the executable is found");
  expect(std::filesystem::equivalent(std::filesystem::path(found), probe, ec),
         "the path found is that directory");

  // The found path needs every byte of its length plus the terminator.
  const std::size_t needed = std::strlen(found) + 1U;
  char tight[1024] = {'x'};
  expect(find_app_content_dir("app_content_test_probe/nested", tight, needed),
         "a buffer exactly the path's size holds it");
  expect(!find_app_content_dir("app_content_test_probe/nested", tight,
                               needed - 1U) &&
             (tight[0] == '\0'),
         "a buffer one byte short is refused, never truncated");

  std::filesystem::remove_all(std::filesystem::path(appDir) /
                                  "app_content_test_probe",
                              ec);
  char missing[1024] = {'x'};
  expect(!find_app_content_dir("app_content_test_probe/nested", missing,
                               sizeof(missing)) &&
             (missing[0] == '\0'),
         "a directory that does not exist is not returned");
}

void check_finds_a_file_beside_executable() noexcept {
  char appDir[1024] = {};
  if (!engine::core::platform_get_app_dir(appDir, sizeof(appDir))) {
    expect(false, "the test knows its own directory");
    return;
  }
  const std::filesystem::path root =
      std::filesystem::path(appDir) / "app_content_file_probe";
  std::error_code ec{};
  std::filesystem::create_directories(root / "folder", ec);
  {
    std::ofstream file(root / "tool", std::ios::binary);
    expect(file.good(), "the probe file can be made beside the test");
  }

  char found[1024] = {};
  expect(find_app_content_file("app_content_file_probe/tool", found,
                               sizeof(found)) &&
             std::filesystem::equivalent(std::filesystem::path(found),
                                         root / "tool", ec),
         "a file beside the executable is found");
  char out[1024] = {'x'};
  expect(!find_app_content_file("app_content_file_probe/folder", out,
                                sizeof(out)) &&
             (out[0] == '\0'),
         "a directory is not a file");
  expect(!find_app_content_dir("app_content_file_probe/tool", out,
                               sizeof(out)) &&
             (out[0] == '\0'),
         "a file is not a directory");
  expect(!find_app_content_file("app_content_file_probe/none", out,
                                sizeof(out)) &&
             (out[0] == '\0'),
         "a file that does not exist is not returned");
  expect(!find_app_content_file("/etc/hosts", out, sizeof(out)),
         "an absolute path is refused");
  std::filesystem::remove_all(root, ec);
}

void check_refuses_paths_that_name_no_content() noexcept {
  char out[256] = {'x'};
  expect(!find_app_content_dir("", out, sizeof(out)) && (out[0] == '\0'),
         "an empty relative path is refused");
  expect(!find_app_content_dir("/etc", out, sizeof(out)),
         "an absolute path is refused");
  expect(!find_app_content_dir("C:/Windows", out, sizeof(out)),
         "a drive path is refused");
  expect(!find_app_content_dir("\\\\server\\share", out, sizeof(out)),
         "a UNC path is refused");
  expect(!find_app_content_dir(nullptr, out, sizeof(out)),
         "no relative path is refused");
  expect(!find_app_content_dir("engine_assets", nullptr, 16U),
         "no output buffer is refused");
}

} // namespace

int main() {
  check_bundle_parent();
  check_bundle_parent_capacity();
  check_finds_content_beside_executable();
  check_finds_a_file_beside_executable();
  check_refuses_paths_that_name_no_content();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d app content check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("app content checks passed\n");
  return 0;
}

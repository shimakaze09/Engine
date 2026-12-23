// Verifies the platform's directories: each is a normalized path or a
// refusal that empties the buffer, environment values never alias, the
// documents folder is one the system names, a folder's file URL escapes
// what a URL cannot carry, and showing a folder refuses what is not one
// and opens nothing in an unattended run.

#include <cstddef>
#include <cstdlib>
#include <cstring>

#include "engine/core/platform.h"
#include "platform_internal.h"

using namespace engine::core;

namespace {

/// Returns whether is normalized directory path.
bool is_normalized_directory_path(const char *path) noexcept {
  if ((path == nullptr) || (path[0] == '\0')) {
    return false;
  }

  if (std::strchr(path, '\\') != nullptr) {
    return false;
  }

  const std::size_t length = std::strlen(path);
  if ((length > 1U) && (path[length - 1U] == '/')) {
    return (length == 3U) && (path[1] == ':');
  }
  return true;
}

bool test_rejects_invalid_buffers() noexcept {
  if (platform_get_temp_dir(nullptr, 0U)) {
    return false;
  }

  char tiny[2] = {'x', 'y'};
  if (platform_get_temp_dir(tiny, sizeof(tiny))) {
    return false;
  }
  return tiny[0] == '\0';
}

bool test_temp_dir() noexcept {
  char path[1024] = {};
  if (!platform_get_temp_dir(path, sizeof(path))) {
    return false;
  }
  return is_normalized_directory_path(path);
}

bool test_app_dir() noexcept {
  char path[1024] = {};
  if (!platform_get_app_dir(path, sizeof(path))) {
    return false;
  }
  return is_normalized_directory_path(path);
}

bool test_save_dir() noexcept {
  char path[1024] = {};
  if (!platform_get_save_dir("EngineTestOrg", "EngineTestApp", path,
                             sizeof(path))) {
    return false;
  }
  if (!is_normalized_directory_path(path)) {
    return false;
  }
  return std::strstr(path, "EngineTestApp") != nullptr;
}

bool test_default_save_dir() noexcept {
  char path[1024] = {};
  if (!platform_get_save_dir(path, sizeof(path))) {
    return false;
  }
  return is_normalized_directory_path(path);
}

/// The documents folder is a normalized path, or a system that names none
/// (a build machine without one) answers false with the buffer emptied.
bool test_documents_dir() noexcept {
  char path[1024] = {'x', '\0'};
  if (!platform_get_documents_dir(path, sizeof(path))) {
    return path[0] == '\0';
  }
  char tiny[2] = {'x', '\0'};
  return is_normalized_directory_path(path) &&
         !platform_get_documents_dir(tiny, sizeof(tiny)) && (tiny[0] == '\0');
}

/// A path's file URL keeps what a URL's path carries as it is and escapes
/// the rest, byte by byte, so any script's name survives.
bool test_file_url() noexcept {
  using platform_detail::file_url;
  char url[64] = {};
  if (!file_url("/home/a-b_c.d~e/My Game#1", url, sizeof(url)) ||
      (std::strcmp(url, "file:///home/a-b_c.d~e/My%20Game%231") != 0)) {
    return false;
  }
  if (!file_url("/\xE6\x88\x91%", url, sizeof(url)) ||
      (std::strcmp(url, "file:///%E6%88%91%25") != 0)) {
    return false;
  }
  // "file://" and "/ab" take eleven bytes with the terminator.
  char exact[11] = {};
  char shortByOne[10] = {'x', '\0'};
  return file_url("/ab", exact, sizeof(exact)) &&
         (std::strcmp(exact, "file:///ab") == 0) &&
         !file_url("/ab", shortByOne, sizeof(shortByOne)) &&
         (shortByOne[0] == '\0') && !file_url("relative", url, sizeof(url)) &&
         (url[0] == '\0') && !file_url("", url, sizeof(url)) &&
         !file_url(nullptr, url, sizeof(url));
}

/// A path that is no folder is refused, and an unattended run opens no
/// window even for one that is.
bool test_show_folder_refusals() noexcept {
  char temp[1024] = {};
  if (platform_show_folder(nullptr) || platform_show_folder("") ||
      platform_show_folder("/no/such/engine/folder") ||
      !platform_get_temp_dir(temp, sizeof(temp))) {
    return false;
  }
  platform_set_unattended(true);
  const bool shown = platform_show_folder(temp);
  platform_set_unattended(false);
  return !shown;
}

bool set_env(const char *name, const char *value) noexcept {
#if defined(_WIN32)
  return _putenv_s(name, value) == 0;
#else
  return setenv(name, value, 1) == 0;
#endif
}

/// Two lookups on one thread keep their own bytes: the first result is
/// still its variable's value after the second call. Unset, empty and
/// too-long values answer false with the buffer emptied.
bool test_env_values_do_not_alias() noexcept {
  if (!set_env("ENGINE_TEST_ENV_FIRST", "first-value") ||
      !set_env("ENGINE_TEST_ENV_SECOND", "second-value") ||
      !set_env("ENGINE_TEST_ENV_EMPTY", "")) {
    return false;
  }
  char first[64] = {};
  char second[64] = {};
  if (!non_empty_env("ENGINE_TEST_ENV_FIRST", first, sizeof(first)) ||
      !non_empty_env("ENGINE_TEST_ENV_SECOND", second, sizeof(second))) {
    return false;
  }
  if ((std::strcmp(first, "first-value") != 0) ||
      (std::strcmp(second, "second-value") != 0)) {
    return false;
  }

  char scratch[64] = {'x', '\0'};
  if (non_empty_env("ENGINE_TEST_ENV_UNSET_NEVER_DEFINED", scratch,
                    sizeof(scratch)) ||
      (scratch[0] != '\0')) {
    return false;
  }
  scratch[0] = 'x';
  if (non_empty_env("ENGINE_TEST_ENV_EMPTY", scratch, sizeof(scratch)) ||
      (scratch[0] != '\0')) {
    return false;
  }
  char tiny[4] = {'x', '\0'};
  if (non_empty_env("ENGINE_TEST_ENV_FIRST", tiny, sizeof(tiny)) ||
      (tiny[0] != '\0')) {
    return false;
  }
  if (non_empty_env(nullptr, scratch, sizeof(scratch)) ||
      non_empty_env("ENGINE_TEST_ENV_FIRST", nullptr, 0U) ||
      non_empty_env("", scratch, sizeof(scratch))) {
    return false;
  }
  return true;
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!test_rejects_invalid_buffers()) {
    return 1;
  }
  if (!test_temp_dir()) {
    return 2;
  }
  if (!test_app_dir()) {
    return 3;
  }
  if (!test_save_dir()) {
    return 4;
  }
  if (!test_default_save_dir()) {
    return 5;
  }
  if (!test_env_values_do_not_alias()) {
    return 6;
  }
  if (!test_documents_dir()) {
    return 7;
  }
  if (!test_file_url()) {
    return 8;
  }
  if (!test_show_folder_refusals()) {
    return 9;
  }
  return 0;
}

// Locates the directories an application ships with: inside the directory
// the executable runs from, then beside a macOS bundle. The bundle check
// is string work kept apart from the filesystem lookup, so every platform
// can test it.

#include "engine/core/app_content.h"

#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/vfs.h"
#include "platform_internal.h"

#include <cstdio>
#include <cstring>
#include <string_view>

namespace engine::core {

namespace {

/// Longest application directory looked through, terminator included.
constexpr std::size_t kMaxAppDirLength = 1024U;

/// True when `relativePath` names a directory under a root: not empty, and
/// neither a POSIX absolute path nor a Windows drive or UNC path.
bool is_relative_content_path(const char *relativePath) noexcept {
  if ((relativePath == nullptr) || (relativePath[0] == '\0')) {
    return false;
  }
  if ((relativePath[0] == '/') || (relativePath[0] == '\\')) {
    return false;
  }
  return relativePath[1] != ':';
}

} // namespace

bool app_bundle_parent_dir(const char *appDir, char *out,
                           std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  if (appDir == nullptr) {
    return false;
  }
  std::string_view dir{appDir};
  while ((dir.size() > 1U) && (dir.back() == '/')) {
    dir.remove_suffix(1U);
  }
  constexpr std::string_view kResources = "/Contents/Resources";
  constexpr std::string_view kBundleSuffix = ".app";
  if (!dir.ends_with(kResources)) {
    return false;
  }
  dir.remove_suffix(kResources.size());
  const std::size_t slash = dir.rfind('/');
  if ((slash == std::string_view::npos) || !dir.ends_with(kBundleSuffix) ||
      (dir.size() - slash - 1U) <= kBundleSuffix.size()) {
    return false;
  }
  // A bundle at the filesystem root is held by the root itself.
  const std::string_view parent =
      (slash == 0U) ? std::string_view{"/"} : dir.substr(0U, slash);
  if ((parent.size() + 1U) > capacity) {
    return false;
  }
  std::memcpy(out, parent.data(), parent.size());
  out[parent.size()] = '\0';
  return true;
}

namespace {

/// The first of the application's locations where `relativePath` names
/// something `exists` accepts, written to `out`.
bool find_app_content(const char *relativePath, char *out,
                      std::size_t capacity,
                      bool (*exists)(const char *) noexcept) noexcept {
  if (!platform_detail::validate_path_output(out, capacity) ||
      !is_relative_content_path(relativePath)) {
    return false;
  }
  char appDir[kMaxAppDirLength] = {};
  if (!platform_get_app_dir(appDir, sizeof(appDir))) {
    return false;
  }
  char bundleParent[kMaxAppDirLength] = {};
  const char *const roots[] = {
      appDir, app_bundle_parent_dir(appDir, bundleParent, sizeof(bundleParent))
                  ? bundleParent
                  : nullptr};
  for (const char *root : roots) {
    if (root == nullptr) {
      continue;
    }
    if (!platform_detail::copy_normalized_path(root, out, capacity) ||
        !platform_detail::append_path_segment(out, capacity, relativePath)) {
      out[0] = '\0';
      char message[160] = {};
      std::snprintf(message, sizeof(message),
                    "'%.40s' under the application directory does not fit "
                    "%zu bytes; that location is skipped",
                    relativePath, capacity);
      log_message(LogLevel::Warning, "platform", message);
      continue;
    }
    if (exists(out)) {
      return true;
    }
    out[0] = '\0';
  }
  return false;
}

} // namespace

bool find_app_content_dir(const char *relativePath, char *out,
                          std::size_t capacity) noexcept {
  return find_app_content(relativePath, out, capacity, &os_directory_exists);
}

bool find_app_content_file(const char *relativePath, char *out,
                           std::size_t capacity) noexcept {
  return find_app_content(relativePath, out, capacity, &os_file_exists);
}

} // namespace engine::core

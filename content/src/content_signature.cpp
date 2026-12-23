// Implements the signatures of content, declared in content_signature.h, as
// the sum of one hash for each path, so the order they are met in does not
// matter.

#include "engine/content/content_signature.h"

#include <filesystem>
#include <string>
#include <system_error>

#include "engine/content/asset_catalog.h"
#include "engine/content/content_walk.h"
#include "engine/core/hash.h"

namespace engine::content {
namespace {

/// The hash of a file that counts as `name`.
std::uint64_t
signature_of(const char *name,
             const std::filesystem::directory_entry &file) noexcept {
  // A size or time that cannot be read counts as the error value the call
  // returns, so the number still changes once it can.
  std::error_code ec{};
  const std::uintmax_t size = file.file_size(ec);
  const auto written = file.last_write_time(ec).time_since_epoch();
  return core::fnv1a_64_append_u64(
      core::fnv1a_64_append_u64(core::fnv1a_64(name),
                                static_cast<std::uint64_t>(size)),
      static_cast<std::uint64_t>(written.count()));
}

} // namespace

std::optional<std::uint64_t> content_signature(const char *osRoot) noexcept {
  if ((osRoot == nullptr) || (osRoot[0] == '\0')) {
    return std::nullopt;
  }
  std::uint64_t sum = 0U;
  const UnreadFolders unread = walk_content(
      std::filesystem::path(osRoot), [&sum](const WalkedPath &path) {
        if (is_hidden_content_path(path.relative.c_str())) {
          return false;
        }
        sum += content_signature_part(path);
        return true;
      });
  return read_no_root(unread) ? std::nullopt
                              : std::optional<std::uint64_t>(sum);
}

std::uint64_t content_signature_part(const char *osRoot,
                                     const char *relative) noexcept {
  if ((osRoot == nullptr) || (relative == nullptr)) {
    return 0U;
  }
  std::error_code ec{};
  return signature_of(relative,
                      std::filesystem::directory_entry(
                          std::filesystem::path(osRoot) / relative, ec));
}

std::uint64_t content_signature_part(const WalkedPath &path) noexcept {
  const char *relative = path.relative.c_str();
  return path.folder ? core::fnv1a_64(relative)
                     : signature_of(relative, path.entry);
}

std::uint64_t file_signature(const char *osPath) noexcept {
  if ((osPath == nullptr) || (osPath[0] == '\0')) {
    return 0U;
  }
  std::error_code ec{};
  const std::filesystem::directory_entry file(std::filesystem::path(osPath),
                                              ec);
  return signature_of(file.path().filename().string().c_str(), file);
}

std::uint64_t
folder_files_signature(const char *osFolder,
                       bool (*counts)(const char *filename)) noexcept {
  if ((osFolder == nullptr) || (counts == nullptr)) {
    return 0U;
  }
  std::uint64_t sum = 0U;
  static_cast<void>(walk_content(
      std::filesystem::path(osFolder), [&sum, counts](const WalkedPath &path) {
        if (!path.folder && counts(path.relative.c_str())) {
          sum += signature_of(path.relative.c_str(), path.entry);
        }
        // Only the files in the folder itself.
        return false;
      }));
  return sum;
}

} // namespace engine::content

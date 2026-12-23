// Implements the signatures of content, declared in content_signature.h, as
// the sum of one hash for each path, so the order they are met in does not
// matter.

#include "engine/content/content_signature.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/content_walk.h"
#include "engine/content/cook_contract.h"
#include "engine/core/file_read.h"
#include "engine/core/hash.h"
#include "engine/core/nothrow_buffer.h"

#include "cook_stamp_lines.h"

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

/// The number of the file at `listed`, a path from `folder`, by that path.
std::uint64_t listed_signature(const std::filesystem::path &folder,
                               const std::string &listed) {
  std::error_code ec{};
  return signature_of(listed.c_str(),
                      std::filesystem::directory_entry(folder / listed, ec));
}

/// The number of the sidecar beside the file at `listed`; 0 for a path too
/// long to have one.
std::uint64_t listed_sidecar_signature(const std::filesystem::path &folder,
                                       const std::string &listed) {
  char sidecar[1024] = {};
  return asset_sidecar_path(listed.c_str(), sidecar, sizeof(sidecar))
             ? listed_signature(folder, sidecar)
             : 0U;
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

CookedFiles cooked_files_signature(const char *osOutput) {
  CookedFiles files{};
  if ((osOutput == nullptr) || (osOutput[0] == '\0')) {
    return files;
  }
  const std::filesystem::path output(osOutput);
  const std::filesystem::path folder = output.parent_path();
  const std::string name = output.filename().string();
  files.made = listed_signature(folder, name + kCookStampSuffix) +
               listed_signature(folder, name + kCookJournalSuffix);
  core::NothrowBuffer<char> bytes{};
  std::size_t size = 0U;
  if (core::read_whole_file((output.string() + kCookStampSuffix).c_str(),
                            &bytes, &size) != core::FileReadResult::Ok) {
    return files;
  }
  std::string_view text(bytes.data(), size);
  while (!text.empty()) {
    const std::string_view line = take_stamp_line(&text);
    const std::string dependency(stamped_file(line, "DEP_HASH").path);
    const std::string made(stamped_file(line, "OUTPUT").path);
    const std::string blocked(
        stamped_file(line, "BLOCKED", kAssetGuidTextLength).path);
    if (!dependency.empty()) {
      files.read += listed_signature(folder, dependency);
    } else if (!made.empty()) {
      files.made += listed_signature(folder, made);
    } else if (!blocked.empty()) {
      files.made += listed_signature(folder, blocked) +
                    listed_sidecar_signature(folder, blocked);
    }
  }
  return files;
}

} // namespace engine::content

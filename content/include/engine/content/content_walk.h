// Declares the one way a folder of content is looked through: every regular
// file and folder below a root, each with its path from there. Links, a
// Windows junction among them, are skipped, so a walk ends and meets no file
// twice. A folder that cannot be read, as one whose path is longer than
// Windows takes, leaves out what is in it and nothing else, and the caller is
// told which it was. What a path means is the caller's.

#pragma once

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace engine::content {

/// One file or folder a walk met. Valid until the visitor returns.
struct WalkedPath final {
  const std::filesystem::directory_entry &entry;
  /// Its path from the root of the walk, '/'-separated.
  const std::string &relative;
  bool folder = false;
};

/// `path`, which a walk of `root` met, from there. A walk joins every name
/// onto the root as it was given, so what follows the root is cut off:
/// std::filesystem's own comparison of the two takes ten times as long as
/// the whole walk.
inline std::string path_below(const std::filesystem::path &root,
                              const std::filesystem::path &path) {
  const std::filesystem::path::string_type &whole = path.native();
  std::size_t start = root.native().size();
  if ((start < whole.size()) &&
      ((whole[start] == '/') ||
       (whole[start] == std::filesystem::path::preferred_separator))) {
    ++start;
  }
  return std::filesystem::path(whole.substr(start)).generic_string();
}

/// Folders a walk could not read to their end, each by its path from the
/// root of the walk; the root itself is "".
using UnreadFolders = std::vector<std::string>;

/// Whether a walk that could not read `unread` did not get to the end of the
/// root's own files.
inline bool read_no_root(const UnreadFolders &unread) {
  return std::find(unread.begin(), unread.end(), std::string()) != unread.end();
}

/// Whether what lies at `relative`, a path below the root of the walk that
/// could not read `unread`, is in one of those folders.
inline bool is_in_unread_folder(const UnreadFolders &unread,
                                const std::string &relative) {
  for (const std::string &folder : unread) {
    if (folder.empty() ||
        ((relative.size() > folder.size()) &&
         (relative[folder.size()] == '/') && relative.starts_with(folder))) {
      return true;
    }
  }
  return false;
}

/// Calls `visit(const WalkedPath &)` for every regular file and folder below
/// `root`, a folder before what is in it, which is left out when the answer
/// for the folder is false; the answer for a file does not matter. Returns the
/// folders it could not read to their end, whose files it may have met in
/// part; none when it read them all. One this user may not read is left out
/// without a word. Reads the disk and allocates: for an author's action, never
/// a frame.
template <typename Visit>
UnreadFolders walk_content(const std::filesystem::path &root, Visit &&visit) {
  constexpr std::filesystem::directory_options kOptions =
      std::filesystem::directory_options::skip_permission_denied;
  UnreadFolders unread{};
  // The folder being read, after those it is in. The recursive iterator of
  // the standard library ends the whole walk at one it cannot read.
  std::vector<std::filesystem::directory_iterator> reading{};
  std::error_code ec{};
  reading.emplace_back(root, kOptions, ec);
  if (ec) {
    unread.emplace_back();
  }
  while (!reading.empty()) {
    if (reading.back() == std::filesystem::directory_iterator{}) {
      reading.pop_back();
      continue;
    }
    const std::filesystem::directory_entry entry = *reading.back();
    reading.back().increment(ec);
    if (ec) {
      unread.push_back(path_below(root, entry.path().parent_path()));
      reading.back() = std::filesystem::directory_iterator{};
    }
    // The entry's own type, not that of what a link leads to.
    std::error_code kindEc{};
    const std::filesystem::file_type type = entry.symlink_status(kindEc).type();
    const bool folder = type == std::filesystem::file_type::directory;
    if (!folder && (type != std::filesystem::file_type::regular)) {
      continue;
    }
    const std::string relative = path_below(root, entry.path());
    if (visit(WalkedPath{entry, relative, folder}) && folder) {
      std::filesystem::directory_iterator inner(entry.path(), kOptions, ec);
      if (ec) {
        unread.push_back(relative);
      }
      reading.push_back(std::move(inner));
    }
  }
  return unread;
}

} // namespace engine::content

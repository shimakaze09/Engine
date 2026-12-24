// The recent-scenes guard every scene-document suite runs inside. Opening
// or saving a scene adds it to the open project's Recent Scenes, stored
// among the per-user data of whoever runs the suite, whose editor menu a
// suite could so fill with paths to deleted test files. The guard keeps the
// run's per-user data in a folder of its own and proves that the lists
// outside it hold, at the end, the bytes they held before.

#pragma once

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <system_error>

#include "../user_data_folder.h"

#include "editor_scene_document.h"

namespace engine::tests {

/// Keeps one suite's per-user data apart and checks the real recent-scenes
/// lists on disarm.
class RecentScenesGuard final {
public:
  /// Remembers the lists stored now and keeps the per-user data in
  /// `folder`, emptied first, with the list in memory forgotten. False when
  /// the folder cannot be made or the system names no per-user one.
  bool arm(const char *folder) {
    m_outside = user_data_dir();
    if (m_outside.empty() || !m_folder.use_empty(folder)) {
      return false;
    }
    m_lists = stored_lists(m_outside);
    engine::editor::recent_scenes_forget();
    return true;
  }

  /// Gives the per-user data back. True when every project's list outside
  /// the folder is what it was at arm, and there is none more; false, with
  /// a line on stderr, when the suite wrote one.
  bool disarm() {
    m_folder.give_back();
    engine::editor::recent_scenes_forget();
    const bool untouched = stored_lists(m_outside) == m_lists;
    if (!untouched) {
      std::fprintf(stderr,
                   "FAIL: the suite changed a real recent-scenes list in %s\n",
                   m_outside.string().c_str());
    }
    return untouched;
  }

private:
  /// The bytes of each project's list, by the project's folder.
  using Lists = std::map<std::string, std::string>;

  /// Every list stored in the per-user folder `data`.
  static Lists stored_lists(const std::filesystem::path &data) {
    Lists lists{};
    std::error_code ec{};
    std::filesystem::directory_iterator project(data / "projects", ec);
    for (; !ec && (project != std::filesystem::directory_iterator{});
         project.increment(ec)) {
      std::ifstream in(project->path() / "editor_recent_scenes.json",
                       std::ios::binary);
      if (in.is_open()) {
        lists.emplace(project->path().string(),
                      std::string(std::istreambuf_iterator<char>(in),
                                  std::istreambuf_iterator<char>()));
      }
    }
    return lists;
  }

  UserDataFolder m_folder{};
  std::filesystem::path m_outside{};
  Lists m_lists{};
};

} // namespace engine::tests

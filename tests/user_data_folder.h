// Keeps what the engine stores per user (the editor's layout and recent
// lists, each project's saves and bindings) in a folder of the running
// test's, so that a suite neither reads nor changes what belongs to whoever
// runs it, and can start again as somebody else.

#pragma once

#include <filesystem>
#include <string>
#include <system_error>

#include "engine/core/platform.h"

#include "environment.h"

namespace engine::tests {

/// The environment variable the platform finds the per-user folder by, the
/// one tests/CMakeLists.txt sets for every suite it runs.
#if defined(_WIN32)
inline constexpr const char *kUserDataVariable = "APPDATA";
#elif defined(__APPLE__)
inline constexpr const char *kUserDataVariable = "HOME";
#else
inline constexpr const char *kUserDataVariable = "XDG_DATA_HOME";
#endif

/// Where the engine keeps its per-user data now, which may not exist yet;
/// empty when the system names no such folder.
inline std::filesystem::path user_data_dir() {
  char folder[1024] = {};
  return core::platform_get_save_dir(folder, sizeof(folder))
             ? std::filesystem::path(folder)
             : std::filesystem::path{};
}

/// Keeps the per-user data in a folder of the test's until it is destroyed,
/// which gives it back to the folder it was in. Main thread, while no other
/// reads the environment.
class UserDataFolder final {
public:
  UserDataFolder() = default;
  ~UserDataFolder() { give_back(); }
  UserDataFolder(const UserDataFolder &) = delete;
  UserDataFolder &operator=(const UserDataFolder &) = delete;

  /// Keeps it in `folder`, created when absent; a relative one lies in the
  /// current directory, wherever the test goes later. False when that
  /// fails, with the per-user data where it was.
  bool use(const std::filesystem::path &folder) {
    std::error_code ec{};
    const std::filesystem::path whole = std::filesystem::absolute(folder, ec);
    if (ec) {
      return false;
    }
    std::filesystem::create_directories(whole, ec);
    if (ec) {
      return false;
    }
    if (!m_held) {
      char former[4096] = {};
      static_cast<void>(
          core::non_empty_env(kUserDataVariable, former, sizeof(former)));
      m_former = former;
    }
    if (!set_environment(kUserDataVariable, whole.string().c_str())) {
      return false;
    }
    m_held = true;
    return true;
  }

  /// The same, with everything that was in `folder` deleted first.
  bool use_empty(const std::filesystem::path &folder) {
    std::error_code ec{};
    std::filesystem::remove_all(folder, ec);
    return !ec && use(folder);
  }

  /// Gives the per-user data back to the folder it was in before the first
  /// use; nothing when it never left.
  void give_back() {
    if (m_held) {
      static_cast<void>(set_environment(kUserDataVariable, m_former.c_str()));
      m_held = false;
    }
  }

private:
  std::string m_former{};
  bool m_held = false;
};

} // namespace engine::tests

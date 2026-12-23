// A folder that is there and that no walk of its parent can read, for the
// tests of what looks through a project's content. Windows takes no path of
// more than about 260 characters unless it is written with the prefix "\\?\",
// which the engine does not use, so a folder made that deep with the prefix is
// one the engine meets and cannot open. No other system has a folder its owner
// meets and cannot read, but for permissions, which a walk passes over without
// a word.

#pragma once

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace engine::tests {

/// Makes such a folder below `parent`, with one file in it, and removes all
/// it made. `made` is false where the system has none, or it could not be
/// made: the case is then skipped.
struct UnreadableFolder final {
  bool made = false;
  /// Its path below `parent`, '/'-separated.
  std::string relative{};

  UnreadableFolder(const std::filesystem::path &parent, const char *fileName) {
#if defined(_WIN32)
    std::error_code ec{};
    std::filesystem::path at =
        L"\\\\?\\" +
        std::filesystem::absolute(parent, ec).make_preferred().native();
    // The last level alone is past the limit.
    constexpr std::size_t kLimit = 260U;
    const std::string level(60U, 'x');
    while (!ec && (at.native().size() < kLimit + 4U)) {
      at /= level;
      relative += (relative.empty() ? "" : "/") + level;
      std::filesystem::create_directory(at, ec);
      if (top_.empty()) {
        top_ = at;
      }
    }
    std::ofstream file(at / fileName, std::ios::binary);
    file << "unreachable";
    made = !ec && file.good();
#else
    static_cast<void>(parent);
    static_cast<void>(fileName);
#endif
  }
  UnreadableFolder(const UnreadableFolder &) = delete;
  UnreadableFolder &operator=(const UnreadableFolder &) = delete;
  ~UnreadableFolder() {
    std::error_code ec{};
    if (!top_.empty()) {
      std::filesystem::remove_all(top_, ec);
    }
  }

private:
  std::filesystem::path top_{};
};

} // namespace engine::tests

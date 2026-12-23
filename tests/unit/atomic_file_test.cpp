// Verifies the atomic authored-file write (audit C-05): new files land
// with exact content, overwrites replace atomically, failures never
// destroy the previous valid file, and the sibling temporary never
// survives a completed or failed commit.

#include "engine/core/atomic_file.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <string>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {

constexpr const char *kPath = "atomic_file_test_tmp.json";
constexpr const char *kTempPrefix = "atomic_file_test_tmp.json.new";

/// Counts leftover temporaries for a destination (any ".new.*" sibling).
std::size_t leftover_temporaries(const char *prefix) {
  std::size_t count = 0U;
  std::error_code ec{};
  for (const auto &entry :
       std::filesystem::directory_iterator(".", ec)) {
    const std::string name = entry.path().filename().string();
    if (name.rfind(prefix, 0U) == 0U) {
      ++count;
    }
  }
  return count;
}

/// Reads the whole file; empty string when missing.
std::string read_all(const char *path) {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  if (file == nullptr) {
    return {};
  }
  char buffer[256] = {};
  const std::size_t read = std::fread(buffer, 1U, sizeof(buffer) - 1U, file);
  std::fclose(file);
  return std::string(buffer, read);
}

/// Removes the destination and any leftover temporaries.
void cleanup() {
  static_cast<void>(std::remove(kPath));
  std::error_code ec{};
  for (const auto &entry :
       std::filesystem::directory_iterator(".", ec)) {
    const std::string name = entry.path().filename().string();
    if (name.rfind(kTempPrefix, 0U) == 0U) {
      std::error_code removeEc{};
      std::filesystem::remove(entry.path(), removeEc);
    }
  }
}

/// EXPECTATION: a fresh write creates the file with exactly the payload
/// and leaves no temporary behind.
int check_fresh_write() {
  cleanup();
  const char *payload = "{\"first\":1}";
  if (!engine::core::atomic_write_file(kPath, payload,
                                       std::strlen(payload))) {
    return 1;
  }
  if (read_all(kPath) != payload) {
    return 2;
  }
  if (leftover_temporaries(kTempPrefix) != 0U) {
    return 3;
  }
  return 0;
}

/// EXPECTATION: overwriting replaces the previous content exactly.
int check_overwrite() {
  const char *payload = "{\"second\":2}";
  if (!engine::core::atomic_write_file(kPath, payload,
                                       std::strlen(payload))) {
    return 10;
  }
  if (read_all(kPath) != payload) {
    return 11;
  }
  return 0;
}

/// EXPECTATION: invalid arguments and unwritable temporary locations fail
/// cleanly without touching the destination.
int check_failed_write_preserves_destination() {
  const std::string before = read_all(kPath);
  if (before.empty()) {
    return 20;
  }

  if (engine::core::atomic_write_file(nullptr, "x", 1U) ||
      engine::core::atomic_write_file(kPath, nullptr, 1U) ||
      engine::core::atomic_write_file(kPath, "x", 0U)) {
    return 21;
  }

  const char *missingDirectory =
      "atomic_file_test_missing_dir/atomic_file_test_tmp.json";
  if (engine::core::atomic_write_file(missingDirectory, "x", 1U)) {
    return 22;
  }

  if (read_all(kPath) != before) {
    return 23;
  }
  return 0;
}

/// EXPECTATION: a rename that cannot replace its destination (a
/// directory) fails, leaves the destination untouched, and removes the
/// temporary.
#ifndef _WIN32
/// EXPECTATION (#572): a destination the author restricted keeps its
/// permission bits across a replacement, and an abandoned replacement
/// (written, never renamed) leaves both its bytes and its bits alone.
int check_destination_mode_survives() {
  cleanup();
  if (!engine::core::atomic_write_file(kPath, "secret", 6U) ||
      (::chmod(kPath, 0600) != 0)) {
    return 60;
  }
  if (!engine::core::atomic_write_file(kPath, "secret v2", 9U)) {
    return 61;
  }
  struct stat info{};
  if ((::stat(kPath, &info) != 0) || ((info.st_mode & 0777U) != 0600U)) {
    std::printf("mode after replacement: %o (expected 600)\n",
                static_cast<unsigned>(info.st_mode & 0777U));
    return 62;
  }
  if (read_all(kPath) != "secret v2") {
    return 63;
  }
  {
    engine::core::AtomicFileWriter writer{};
    if (!writer.begin(kPath) || !writer.write("abandoned", 9U)) {
      return 64;
    }
    writer.abort();
  }
  if ((::stat(kPath, &info) != 0) || ((info.st_mode & 0777U) != 0600U) ||
      (read_all(kPath) != "secret v2") ||
      (leftover_temporaries(kTempPrefix) != 0U)) {
    return 65;
  }
  return 0;
}

/// EXPECTATION (#572): a symlinked destination is written through: the
/// target receives the bytes, the link stays a link, and no temporary is
/// left beside either.
int check_symlink_written_through() {
  cleanup();
  const char *target = "atomic_file_test_link_target.json";
  const char *link = "atomic_file_test_link.json";
  std::error_code ec{};
  std::filesystem::remove(target, ec);
  std::filesystem::remove(link, ec);
  if (!engine::core::atomic_write_file(target, "old", 3U)) {
    return 70;
  }
  std::filesystem::create_symlink(target, link, ec);
  if (ec) {
    return 71;
  }
  const bool wrote = engine::core::atomic_write_file(link, "through", 7U);
  const bool stillLink = std::filesystem::is_symlink(link, ec) && !ec;
  const std::string targetBytes = read_all(target);
  const std::size_t leftovers =
      leftover_temporaries("atomic_file_test_link.json.new") +
      leftover_temporaries("atomic_file_test_link_target.json.new");
  std::filesystem::remove(link, ec);
  std::filesystem::remove(target, ec);
  if (!wrote) {
    return 72;
  }
  if (!stillLink) {
    return 73; // the link was replaced by a plain file
  }
  if (targetBytes != "through") {
    return 74;
  }
  if (leftovers != 0U) {
    return 75;
  }
  return 0;
}
#endif

int check_rename_failure_cleans_temporary() {
  const char *directoryTarget = "atomic_file_test_dir_target";
  std::error_code ec{};
  std::filesystem::remove_all(directoryTarget, ec);
  if (!std::filesystem::create_directory(directoryTarget, ec) || ec) {
    return 30;
  }

  const bool wrote =
      engine::core::atomic_write_file(directoryTarget, "x", 1U);
  const bool stillDirectory = std::filesystem::is_directory(directoryTarget);
  const bool tempGone =
      leftover_temporaries("atomic_file_test_dir_target.new") == 0U;
  std::filesystem::remove_all(directoryTarget, ec);

  if (wrote || !stillDirectory || !tempGone) {
    return 31;
  }
  return 0;
}

} // namespace

/// EXPECTATION: a prepared writer leaves the destination as it is, so its
/// caller can look at it once more, takes no more bytes and opens no other
/// file; commit then replaces the destination, and abort or destruction
/// leaves it, with no temporary behind.
int check_prepared_writer() {
  cleanup();
  if (!engine::core::atomic_write_file(kPath, "old", 3U)) {
    return 80;
  }
  engine::core::AtomicFileWriter writer{};
  if (writer.prepare() || !writer.begin(kPath) || !writer.write("new", 3U) ||
      !writer.prepare()) {
    return 81;
  }
  if ((read_all(kPath) != "old") || (leftover_temporaries(kTempPrefix) != 1U)) {
    return 82;
  }
  if (writer.prepare() || writer.write("more", 4U) || writer.begin(kPath)) {
    return 83;
  }
  if (!writer.commit() || writer.commit() || (read_all(kPath) != "new") ||
      (leftover_temporaries(kTempPrefix) != 0U)) {
    return 84;
  }
  for (const bool abort : {true, false}) {
    engine::core::AtomicFileWriter discarded{};
    if (!discarded.begin(kPath) || !discarded.write("doomed", 6U) ||
        !discarded.prepare()) {
      return 85;
    }
    if (abort) {
      discarded.abort();
      if (discarded.commit() || !discarded.begin(kPath)) {
        return 86;
      }
    }
  }
  return ((read_all(kPath) == "new") &&
          (leftover_temporaries(kTempPrefix) == 0U))
             ? 0
             : 87;
}

/// EXPECTATION: a file that a writer has open or prepared is known by its name
/// for one that is not in place yet, wherever it is, and nothing else is.
int check_staged_file_known() {
  cleanup();
  engine::core::AtomicFileWriter writer{};
  if (!writer.begin(kPath) || !writer.write("new", 3U) || !writer.prepare()) {
    return 90;
  }
  std::error_code ec{};
  int staged = 0;
  for (const auto &entry : std::filesystem::directory_iterator(".", ec)) {
    const std::string name = entry.path().filename().string();
    if (name.rfind(kTempPrefix, 0U) == 0U) {
      ++staged;
      if (!engine::core::is_staged_file(name.c_str()) ||
          !engine::core::is_staged_file(entry.path().string().c_str())) {
        return 91;
      }
    }
  }
  if ((staged != 1) || !writer.commit()) {
    return 92;
  }
  for (const char *other :
       {kPath, "", "a.new", "a.new.1", "a.new.1.", "a.new.1.x", "a.new..1",
        "a.new.x.1", "a.renew.1.2", "a.1.2", "new.1.2", ".new.1.2", ".1.2",
        "1.2"}) {
    if (engine::core::is_staged_file(other)) {
      std::printf("'%s' was taken for a staged file\n", other);
      return 93;
    }
  }
  return engine::core::is_staged_file(nullptr) ? 94 : 0;
}

/// Runs this executable or test program.
/// EXPECTATION (review item 9): the streaming writer concatenates its
/// chunks into exactly the destination bytes on commit, an abort (or
/// destruction mid-stage) leaves the previous destination intact with
/// no temporary behind, misuse (write/commit without begin, double
/// begin) fails by return value, and a commit whose rename target is a
/// directory fails while preserving it.
int check_streaming_writer() {
  cleanup();

  engine::core::AtomicFileWriter writer{};
  if (writer.write("x", 1U) || writer.commit()) {
    return 30;
  }
  if (!writer.begin(kPath) || writer.begin(kPath)) {
    return 31;
  }
  if (!writer.write("chunk-a|", 8U) || !writer.write("chunk-b", 7U) ||
      !writer.commit()) {
    return 32;
  }
  if (read_all(kPath) != "chunk-a|chunk-b") {
    return 33;
  }
  if (leftover_temporaries(kTempPrefix) != 0U) {
    return 34;
  }

  {
    engine::core::AtomicFileWriter aborted{};
    if (!aborted.begin(kPath) || !aborted.write("doomed", 6U)) {
      return 35;
    }
    aborted.abort();
    if (aborted.commit()) {
      return 36;
    }
  }
  {
    engine::core::AtomicFileWriter destructed{};
    if (!destructed.begin(kPath) || !destructed.write("doomed", 6U)) {
      return 37;
    }
    // Destructor must discard the stage.
  }
  if (read_all(kPath) != "chunk-a|chunk-b") {
    return 38;
  }
  if (leftover_temporaries(kTempPrefix) != 0U) {
    return 39;
  }

  const char *directoryTarget = "atomic_file_test_writer_dir";
  std::error_code ec{};
  std::filesystem::remove_all(directoryTarget, ec);
  if (!std::filesystem::create_directory(directoryTarget, ec) || ec) {
    return 40;
  }
  engine::core::AtomicFileWriter blocked{};
  const bool blockedCommit = blocked.begin(directoryTarget) &&
                             blocked.write("data", 4U) && blocked.commit();
  const bool directorySurvived = std::filesystem::is_directory(
      directoryTarget, ec);
  std::filesystem::remove_all(directoryTarget, ec);
  if (blockedCommit || !directorySurvived) {
    return 41;
  }
  return 0;
}

/// EXPECTATION (PR #51 review): a destination path that fits the writer's
/// buffer while its ".new" temporary name does not is refused by begin
/// without arming cleanup — the truncated temporary aliases the
/// destination byte-for-byte at the boundary, so the base revision's
/// destructor deleted the destination file a failed begin promised to
/// leave untouched.
int check_overlong_temp_path_leaves_destination() {
  const char *baseDirectory = "atomic_file_test_overlong_dir";
  std::error_code ec{};
  std::filesystem::remove_all(baseDirectory, ec);
  if (!std::filesystem::create_directory(baseDirectory, ec) || ec) {
    return 50;
  }

  char victimPath[1100] = {};
  std::snprintf(victimPath, sizeof(victimPath), "%s", baseDirectory);
  std::size_t length = std::strlen(victimPath);
  char segment[102] = {};
  segment[0] = '/';
  std::memset(segment + 1, 'd', 100U);
  while ((length + 101U + 2U) <= 1023U) {
    std::memcpy(victimPath + length, segment, 101U);
    length += 101U;
    victimPath[length] = '\0';
    if (!std::filesystem::create_directory(victimPath, ec) || ec) {
      std::printf("overlong-path setup unsupported here — skipped\n");
      std::filesystem::remove_all(baseDirectory, ec);
      return 0;
    }
  }
  victimPath[length] = '/';
  ++length;
  while (length < 1023U) {
    victimPath[length] = 'f';
    ++length;
  }
  victimPath[length] = '\0';

  std::FILE *victim = nullptr;
#ifdef _WIN32
  if (fopen_s(&victim, victimPath, "wb") != 0) {
    victim = nullptr;
  }
#else
  victim = std::fopen(victimPath, "wb");
#endif
  if (victim == nullptr) {
    std::printf("overlong-path setup unsupported here — skipped\n");
    std::filesystem::remove_all(baseDirectory, ec);
    return 0;
  }
  std::fputs("victim", victim);
  std::fclose(victim);

  {
    engine::core::AtomicFileWriter writer{};
    if (writer.begin(victimPath)) {
      writer.abort();
      std::filesystem::remove_all(baseDirectory, ec);
      return 53;
    }
  }

  const std::string survivor = read_all(victimPath);
  std::filesystem::remove_all(baseDirectory, ec);
  if (survivor != "victim") {
    return 54;
  }
  return 0;
}

int main() {
  int result = check_fresh_write();
#ifndef _WIN32
  if (result == 0) {
    result = check_destination_mode_survives();
  }
  if (result == 0) {
    result = check_symlink_written_through();
  }
#endif
  if (result == 0) {
    result = check_overwrite();
  }
  if (result == 0) {
    result = check_failed_write_preserves_destination();
  }
  if (result == 0) {
    result = check_rename_failure_cleans_temporary();
  }
  if (result == 0) {
    result = check_streaming_writer();
  }
  if (result == 0) {
    result = check_prepared_writer();
  }
  if (result == 0) {
    result = check_staged_file_known();
  }
  if (result == 0) {
    result = check_overlong_temp_path_leaves_destination();
  }
  cleanup();

  if (result != 0) {
    std::fprintf(stderr, "atomic_file_test failed: %d\n", result);
    return result;
  }
  std::printf("atomic_file_test: all tests passed\n");
  return 0;
}

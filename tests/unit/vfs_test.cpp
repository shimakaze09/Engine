// Verifies vfs test behavior for the Engine test suite.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <system_error>

#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "vfs_test_hooks.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#endif

using namespace engine::core;

namespace {

bool test_init_shutdown() noexcept {
  if (!initialize_vfs()) {
    return false;
  }
  shutdown_vfs();
  return true;
}

bool test_mount_unmount() noexcept {
  if (!initialize_vfs()) {
    return false;
  }

  if (!mount("data", ".")) {
    shutdown_vfs();
    return false;
  }

  // Unmount known prefix succeeds.
  if (!unmount("data")) {
    shutdown_vfs();
    return false;
  }

  // Unmount unknown prefix fails.
  if (unmount("data")) {
    shutdown_vfs();
    return false;
  }

  shutdown_vfs();
  return true;
}

bool test_path_resolution() noexcept {
  if (!initialize_vfs()) {
    return false;
  }

  if (!mount("assets", ".")) {
    shutdown_vfs();
    return false;
  }

  char resolved[512] = {};
  if (!vfs_resolve_os_path("assets/test.txt", resolved, sizeof(resolved))) {
    shutdown_vfs();
    return false;
  }

  // Should be "./test.txt"
  if (std::strcmp(resolved, "./test.txt") != 0) {
    shutdown_vfs();
    return false;
  }

  // Unmounted prefix should fail.
  if (vfs_resolve_os_path("unknown/test.txt", resolved, sizeof(resolved))) {
    shutdown_vfs();
    return false;
  }

  const char *badPaths[] = {
      "assets/../outside.txt",
      "assets/sub/../../outside.txt",
      "assets/./same.txt",
      "assets/sub/./same.txt",
      "assets//absolute-like.txt",
      "assets/C:/outside.txt",
      "assets/sub/D:/outside.txt",
      "assets\\..\\outside.txt",
      "assets\\C:\\outside.txt",
  };
  for (const char *path : badPaths) {
    if (vfs_resolve_os_path(path, resolved, sizeof(resolved))) {
      shutdown_vfs();
      return false;
    }
  }

  shutdown_vfs();
  return true;
}

bool test_read_write_roundtrip() noexcept {
  if (!initialize_logging()) {
    return false;
  }
  if (!initialize_vfs()) {
    shutdown_logging();
    return false;
  }

  if (!mount("tmp", ".")) {
    shutdown_vfs();
    shutdown_logging();
    return false;
  }

  const char *testData = "Hello, VFS!";
  const std::size_t testSize = std::strlen(testData);

  if (!vfs_write_text("tmp/_vfs_test_file.txt", testData, testSize)) {
    shutdown_vfs();
    shutdown_logging();
    return false;
  }

  char *readBack = nullptr;
  std::size_t readSize = 0U;
  if (!vfs_read_text("tmp/_vfs_test_file.txt", &readBack, &readSize)) {
    shutdown_vfs();
    shutdown_logging();
    return false;
  }

  bool ok = (readSize == testSize)
            && (std::memcmp(readBack, testData, testSize) == 0);
  vfs_free(readBack);

  std::remove("_vfs_test_file.txt");

  shutdown_vfs();
  shutdown_logging();
  return ok;
}

bool test_file_exists() noexcept {
  if (!initialize_vfs()) {
    return false;
  }

  if (!mount("root", ".")) {
    shutdown_vfs();
    return false;
  }

  const char *data = "x";
  if (!vfs_write_binary("root/_vfs_exist_test.dat", data, 1U)) {
    shutdown_vfs();
    return false;
  }

  if (!vfs_file_exists("root/_vfs_exist_test.dat")) {
    std::remove("_vfs_exist_test.dat");
    shutdown_vfs();
    return false;
  }

  // Non-existent file should return false.
  if (vfs_file_exists("root/_vfs_no_such_file_12345.dat")) {
    std::remove("_vfs_exist_test.dat");
    shutdown_vfs();
    return false;
  }

  std::remove("_vfs_exist_test.dat");
  shutdown_vfs();
  return true;
}

/// vfs_file_size reports a regular file's exact byte count (zero included)
/// from metadata, and refuses a directory, a missing file, an unmounted
/// path, and a null output.
bool test_file_size() noexcept {
  namespace fs = std::filesystem;
  if (!initialize_vfs()) {
    return false;
  }
  if (!mount("root", ".")) {
    shutdown_vfs();
    return false;
  }

  const char *data = "12345";
  bool ok = vfs_write_binary("root/_vfs_size_test.dat", data, 5U) &&
            vfs_write_binary("root/_vfs_size_empty.dat", data, 0U);
  std::error_code ec{};
  fs::remove_all("_vfs_size_dir", ec);
  ec.clear();
  ok = ok && fs::create_directory("_vfs_size_dir", ec) && !ec;

  std::uint64_t size = 99U;
  ok = ok && vfs_file_size("root/_vfs_size_test.dat", &size) && (size == 5U);
  ok = ok && vfs_file_size("root/_vfs_size_empty.dat", &size) && (size == 0U);
  ok = ok && !vfs_file_size("root/_vfs_size_dir", &size);
  ok = ok && !vfs_file_size("root/_vfs_size_missing.dat", &size);
  ok = ok && !vfs_file_size("unmounted/_vfs_size_test.dat", &size);
  ok = ok && !vfs_file_size("root/_vfs_size_test.dat", nullptr);

  fs::remove_all("_vfs_size_dir", ec);
  std::remove("_vfs_size_test.dat");
  std::remove("_vfs_size_empty.dat");
  shutdown_vfs();
  return ok;
}

/// vfs_read_binary_bounded reads a file at or under the bound, refuses one
/// over it with the measured size and no buffer, admits an empty file
/// under a zero bound, and reports an unresolvable path distinctly.
bool test_read_binary_bounded() noexcept {
  if (!initialize_vfs()) {
    return false;
  }
  if (!mount("root", ".")) {
    shutdown_vfs();
    return false;
  }

  const char *data = "12345";
  bool ok = vfs_write_binary("root/_vfs_bounded_test.dat", data, 5U) &&
            vfs_write_binary("root/_vfs_bounded_empty.dat", data, 0U);

  void *buffer = nullptr;
  std::size_t size = 99U;
  ok = ok && (vfs_read_binary_bounded("root/_vfs_bounded_test.dat", 4U,
                                      &buffer, &size).kind ==
              FailureKind::CapacityExhausted);
  ok = ok && (buffer == nullptr) && (size == 5U);

  size = 99U;
  ok = ok && (vfs_read_binary_bounded("root/_vfs_bounded_test.dat", 5U,
                                      &buffer, &size).kind ==
              FailureKind::Ok);
  ok = ok && (buffer != nullptr) && (size == 5U) &&
       (std::memcmp(buffer, data, 5U) == 0);
  vfs_free(buffer);
  buffer = nullptr;

  ok = ok && (vfs_read_binary_bounded("root/_vfs_bounded_empty.dat", 0U,
                                      &buffer, &size).kind ==
              FailureKind::Ok);
  ok = ok && (size == 0U);
  vfs_free(buffer);
  buffer = nullptr;

  ok = ok && (vfs_read_binary_bounded("root/_vfs_bounded_missing.dat", 5U,
                                      &buffer, &size).kind ==
              FailureKind::NotFound);
  ok = ok && (vfs_read_binary_bounded("unmounted/_vfs_bounded_test.dat", 5U,
                                      &buffer, &size).kind ==
              FailureKind::NotFound);
  ok = ok && (vfs_read_binary_bounded("root/_vfs_bounded_test.dat", 5U,
                                      nullptr, &size).kind ==
              FailureKind::InvalidArgument);
  ok = ok && (buffer == nullptr);

  std::remove("_vfs_bounded_test.dat");
  std::remove("_vfs_bounded_empty.dat");
  shutdown_vfs();
  return ok;
}

bool test_mtime() noexcept {
  if (!initialize_vfs()) {
    return false;
  }

  if (!mount("root", ".")) {
    shutdown_vfs();
    return false;
  }

  const char *data = "mtime";
  if (!vfs_write_binary("root/_vfs_mtime_test.dat", data, 5U)) {
    shutdown_vfs();
    return false;
  }

  const auto mtime = vfs_file_mtime("root/_vfs_mtime_test.dat");
  std::remove("_vfs_mtime_test.dat");
  shutdown_vfs();

  return mtime > 0;
}

/// Two modification times inside one second compare unequal: the shader
/// and script watchers detect a change by mtime inequality, so a recook or
/// a save landing within a second of the previous one must not be missed.
bool test_mtime_subsecond() noexcept {
  namespace fs = std::filesystem;
  if (!initialize_vfs()) {
    return false;
  }
  if (!mount("root", ".")) {
    shutdown_vfs();
    return false;
  }

  const char *osPath = "_vfs_mtime_subsecond.dat";
  const char *virtualPath = "root/_vfs_mtime_subsecond.dat";
  bool ok = vfs_write_binary(virtualPath, "t", 1U);

  // Pin the timestamps explicitly rather than racing two writes against
  // the clock: a whole second, then 250 ms later.
  std::error_code ec;
  const auto base = fs::file_time_type::clock::now();
  const auto wholeSecond =
      fs::file_time_type(std::chrono::duration_cast<std::chrono::seconds>(
          base.time_since_epoch()));
  fs::last_write_time(osPath, wholeSecond, ec);
  ok = ok && !ec;
  const std::int64_t first = vfs_file_mtime(virtualPath);
  fs::last_write_time(osPath, wholeSecond + std::chrono::milliseconds(250),
                      ec);
  ok = ok && !ec;
  const std::int64_t second = vfs_file_mtime(virtualPath);

  // Both paths to the reading agree, and the OS-path form matches.
  ok = ok && (first > 0) && (second > 0) &&
       ((second - first) == 250000000LL) &&
       (file_mtime_ns(osPath) == second) && (file_mtime_ns("") == 0) &&
       (file_mtime_ns(nullptr) == 0) &&
       (file_mtime_ns("_vfs_mtime_missing.dat") == 0);

  std::remove(osPath);
  shutdown_vfs();
  return ok;
}

/// The range conversions behind file_mtime_ns saturate at both ends of
/// the signed nanosecond count instead of wrapping: the edge second and
/// its remainder are exact, one nanosecond past either edge is the bound,
/// and the nanosecond field folds whole seconds and negative values in.
bool test_mtime_range_conversion() noexcept {
  constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
  constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
  bool ok = true;

  // POSIX seconds + nanoseconds.
  ok = ok && (file_time_ns_from_unix(0, 0) == 0);
  ok = ok && (file_time_ns_from_unix(1, 5) == 1000000005LL);
  ok = ok && (file_time_ns_from_unix(-1, 500000000) == -500000000LL);
  ok = ok && (file_time_ns_from_unix(9223372036LL, 854775807) == kMax);
  ok = ok && (file_time_ns_from_unix(9223372036LL, 854775808) == kMax);
  ok = ok && (file_time_ns_from_unix(9223372037LL, 0) == kMax);
  ok = ok && (file_time_ns_from_unix(13569465600LL, 0) == kMax); // 2400-01-01
  ok = ok && (file_time_ns_from_unix(kMax, kMax) == kMax);
  ok = ok && (file_time_ns_from_unix(-9223372036LL, 0) ==
              -9223372036000000000LL);
  ok = ok && (file_time_ns_from_unix(-9223372037LL, 145224192) == kMin);
  ok = ok && (file_time_ns_from_unix(-9223372037LL, 145224193) == kMin + 1);
  ok = ok && (file_time_ns_from_unix(-9223372037LL, 145224191) == kMin);
  ok = ok && (file_time_ns_from_unix(-9223372038LL, 999999999) == kMin);
  ok = ok && (file_time_ns_from_unix(kMin, kMin) == kMin);
  // Whole seconds and negative values in the nanosecond field fold in.
  ok = ok && (file_time_ns_from_unix(0, 2500000000LL) == 2500000000LL);
  ok = ok && (file_time_ns_from_unix(5, -7000000000LL) == -2000000000LL);
  ok = ok && (file_time_ns_from_unix(0, -1) == -1);
  ok = ok && (file_time_ns_from_unix(9223372035LL, 1999999999LL) == kMax);

  // Windows FILETIME ticks (100 ns since 1601-01-01).
  constexpr std::uint64_t kEpochTicks = 116444736000000000ULL;
  ok = ok && (file_time_ns_from_filetime(kEpochTicks) == 0);
  ok = ok && (file_time_ns_from_filetime(kEpochTicks + 1U) == 100);
  ok = ok && (file_time_ns_from_filetime(kEpochTicks - 1U) == -100);
  ok = ok && (file_time_ns_from_filetime(kEpochTicks + 92233720368547758ULL) ==
              9223372036854775800LL);
  ok = ok && (file_time_ns_from_filetime(kEpochTicks + 92233720368547759ULL) ==
              kMax);
  ok = ok && (file_time_ns_from_filetime(
                  std::numeric_limits<std::uint64_t>::max()) == kMax);
  ok = ok && (file_time_ns_from_filetime(kEpochTicks - 92233720368547758ULL) ==
              -9223372036854775800LL);
  ok = ok && (file_time_ns_from_filetime(kEpochTicks - 92233720368547759ULL) ==
              kMin);
  ok = ok && (file_time_ns_from_filetime(0U) == kMin); // 1601-01-01
  return ok;
}

/// Stamps a file's modification time straight through the OS, bypassing
/// the engine, and reports whether the filesystem stored exactly that
/// stamp (a filesystem with a narrower timestamp range clamps or refuses
/// a far-future date, which the caller then treats as untestable here).
bool stamp_mtime_unix(const char *osPath, std::int64_t seconds,
                      std::int64_t nanoseconds) noexcept {
#if defined(_WIN32)
  HANDLE file = CreateFileA(osPath, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                            nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return false;
  }
  ULARGE_INTEGER ticks{};
  ticks.QuadPart = 116444736000000000ULL +
                   (static_cast<std::uint64_t>(seconds) * 10000000ULL) +
                   (static_cast<std::uint64_t>(nanoseconds) / 100ULL);
  FILETIME stamp{};
  stamp.dwLowDateTime = ticks.LowPart;
  stamp.dwHighDateTime = ticks.HighPart;
  const bool set = SetFileTime(file, nullptr, nullptr, &stamp) != 0;
  CloseHandle(file);
  if (!set) {
    return false;
  }
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (GetFileAttributesExA(osPath, GetFileExInfoStandard, &data) == 0) {
    return false;
  }
  return (data.ftLastWriteTime.dwLowDateTime == stamp.dwLowDateTime) &&
         (data.ftLastWriteTime.dwHighDateTime == stamp.dwHighDateTime);
#else
  timespec times[2] = {};
  times[0].tv_nsec = UTIME_OMIT;
  times[1].tv_sec = static_cast<time_t>(seconds);
  times[1].tv_nsec = static_cast<long>(nanoseconds);
  if (utimensat(AT_FDCWD, osPath, times, 0) != 0) {
    return false;
  }
  struct stat st{};
  if (stat(osPath, &st) != 0) {
    return false;
  }
#if defined(__APPLE__)
  const timespec &modified = st.st_mtimespec;
#else
  const timespec &modified = st.st_mtim;
#endif
  return (static_cast<std::int64_t>(modified.tv_sec) == seconds) &&
         (static_cast<std::int64_t>(modified.tv_nsec) == nanoseconds);
#endif
}

/// A real file stamped in the far future reads through the production
/// path as the saturated bound, never a wrapped value, and a file stamped
/// at the last representable date reads exactly. A filesystem that cannot
/// store the far-future stamp (its own timestamp range ends earlier) skips
/// that half; the in-range stamp is asserted everywhere.
bool test_mtime_far_future() noexcept {
  if (!initialize_vfs()) {
    return false;
  }
  if (!mount("root", ".")) {
    shutdown_vfs();
    return false;
  }

  const char *osPath = "_vfs_mtime_far_future.dat";
  const char *virtualPath = "root/_vfs_mtime_far_future.dat";
  bool ok = vfs_write_binary(virtualPath, "t", 1U);

  // 2200-01-01T00:00:00.1234567Z: inside the range, read back exactly on
  // every platform (the fraction is a whole number of Windows 100 ns ticks,
  // the coarsest stamp precision the header promises).
  ok = ok && stamp_mtime_unix(osPath, 7258118400LL, 123456700LL);
  ok = ok && (vfs_file_mtime(virtualPath) == 7258118400123456700LL);
  ok = ok && (file_mtime_ns(osPath) == 7258118400123456700LL);

  // 2400-01-01T00:00:00.5Z: beyond the range, reads as the upper bound
  // wherever the filesystem stores it (ext4 and NTFS do).
  if (stamp_mtime_unix(osPath, 13569465600LL, 500000000LL)) {
    constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
    ok = ok && (vfs_file_mtime(virtualPath) == kMax);
    ok = ok && (file_mtime_ns(osPath) == kMax);
  } else {
    std::printf("vfs mtime far-future: filesystem cannot store a "
                "year-2400 stamp; saturation covered by the pure "
                "conversion test only\n");
  }

  std::remove(osPath);
  shutdown_vfs();
  return ok;
}

/// Fault injection (audit P2-7): a write whose atomic rename cannot
/// replace its destination (a directory) fails, a pre-existing sibling
/// file written earlier keeps its bytes after a failed overwrite of a
/// directory-shadowed name, and no ".new" temporary survives.
bool test_write_failure_preserves_existing() noexcept {
  namespace fs = std::filesystem;
  if (!initialize_vfs()) {
    return false;
  }
  if (!mount("root", ".")) {
    shutdown_vfs();
    return false;
  }

  const char *previous = "previous-bytes";
  bool ok = vfs_write_binary("root/_vfs_atomic_keep.dat", previous,
                             std::strlen(previous));

  std::error_code ec{};
  fs::remove_all("_vfs_atomic_dir", ec);
  ec.clear();
  ok = ok && fs::create_directory("_vfs_atomic_dir", ec) && !ec;

  ok = ok && !vfs_write_binary("root/_vfs_atomic_dir", "x", 1U);
  ok = ok && fs::is_directory("_vfs_atomic_dir", ec);

  char *readBack = nullptr;
  std::size_t readSize = 0U;
  if (ok && vfs_read_text("root/_vfs_atomic_keep.dat", &readBack, &readSize)) {
    ok = (readSize == std::strlen(previous)) &&
         (std::memcmp(readBack, previous, readSize) == 0);
    vfs_free(readBack);
  } else {
    ok = false;
  }

  std::size_t leftovers = 0U;
  for (const auto &entry : fs::directory_iterator(".", ec)) {
    const std::string name = entry.path().filename().string();
    if (name.rfind("_vfs_atomic_dir.new", 0U) == 0U) {
      ++leftovers;
    }
  }

  fs::remove_all("_vfs_atomic_dir", ec);
  std::remove("_vfs_atomic_keep.dat");
  shutdown_vfs();
  return ok && (leftovers == 0U);
}

bool test_longest_prefix_match() noexcept {
  if (!initialize_vfs()) {
    return false;
  }

  // Mount two prefixes where one is a sub-prefix of the other.
  if (!mount("assets", "/general")) {
    shutdown_vfs();
    return false;
  }
  if (!mount("assets/textures", "/textures")) {
    shutdown_vfs();
    return false;
  }

  char resolved[512] = {};

  // "assets/textures/foo.png" should match the longer "assets/textures" prefix.
  if (!vfs_resolve_os_path(
          "assets/textures/foo.png", resolved, sizeof(resolved))) {
    shutdown_vfs();
    return false;
  }
  if (std::strcmp(resolved, "/textures/foo.png") != 0) {
    shutdown_vfs();
    return false;
  }

  // "assets/sounds/bar.wav" should match the shorter "assets" prefix.
  if (!vfs_resolve_os_path(
          "assets/sounds/bar.wav", resolved, sizeof(resolved))) {
    shutdown_vfs();
    return false;
  }
  if (std::strcmp(resolved, "/general/sounds/bar.wav") != 0) {
    shutdown_vfs();
    return false;
  }

  shutdown_vfs();
  return true;
}

// Regression for issue #113: trailing-slash and backslash prefix forms must
// identify the same mount for remount, unmount, and resolution.
bool test_prefix_form_equivalence() noexcept {
  if (!initialize_vfs()) {
    return false;
  }

  // Remounting the trailing-slash form must replace the plain-form entry,
  // not append a shadowed duplicate, so resolution follows the new target.
  if (!mount("assets", "/first") || !mount("assets/", "/second")) {
    shutdown_vfs();
    return false;
  }
  char resolved[512] = {};
  if (!vfs_resolve_os_path("assets/foo.txt", resolved, sizeof(resolved)) ||
      (std::strcmp(resolved, "/second/foo.txt") != 0)) {
    shutdown_vfs();
    return false;
  }
  // Backslash form remounts the same entry too.
  if (!mount("assets\\", "/third") ||
      !vfs_resolve_os_path("assets/foo.txt", resolved, sizeof(resolved)) ||
      (std::strcmp(resolved, "/third/foo.txt") != 0)) {
    shutdown_vfs();
    return false;
  }

  // Every equivalent form unmounts the single entry; the second unmount of
  // any form must report no such mount.
  if (!unmount("assets/")) {
    shutdown_vfs();
    return false;
  }
  if (unmount("assets") || unmount("assets\\")) {
    shutdown_vfs();
    return false;
  }
  if (vfs_resolve_os_path("assets/foo.txt", resolved, sizeof(resolved))) {
    shutdown_vfs();
    return false;
  }

  // A prefix that normalizes to empty ("/" loses its trailing slash) is
  // rejected rather than stored as an unmountable empty entry.
  if (mount("/", "/root") || mount("\\", "/root")) {
    shutdown_vfs();
    return false;
  }

  shutdown_vfs();
  return true;
}

// Regression for issue #113: repeated trailing-slash mount/unmount cycles
// must not consume extra mount-table slots, and nested mounts keep their
// longest-prefix behavior across slash forms.
bool test_prefix_remount_cycles_and_nested() noexcept {
  if (!initialize_vfs()) {
    return false;
  }

  // 64 cycles far exceeds the fixed table capacity, so any leaked slot
  // would surface as a failed mount or a stale resolution target.
  for (int cycle = 0; cycle < 64; ++cycle) {
    const bool slashForm = (cycle % 2) == 0;
    if (!mount(slashForm ? "cycle/" : "cycle", "/cycle")) {
      shutdown_vfs();
      return false;
    }
    if (!unmount(slashForm ? "cycle" : "cycle/")) {
      shutdown_vfs();
      return false;
    }
  }

  // Repeated remounts (no unmount) must reuse the one entry as well.
  for (int cycle = 0; cycle < 64; ++cycle) {
    if (!mount("stack/", "/stack")) {
      shutdown_vfs();
      return false;
    }
  }
  char resolved[512] = {};
  if (!vfs_resolve_os_path("stack/a", resolved, sizeof(resolved)) ||
      (std::strcmp(resolved, "/stack/a") != 0)) {
    shutdown_vfs();
    return false;
  }

  // Nested mounts registered with mixed slash forms still resolve by the
  // longest matching prefix and unmount independently.
  if (!mount("game/", "/game") || !mount("game/audio/", "/audio")) {
    shutdown_vfs();
    return false;
  }
  if (!vfs_resolve_os_path("game/audio/hit.wav", resolved,
                           sizeof(resolved)) ||
      (std::strcmp(resolved, "/audio/hit.wav") != 0)) {
    shutdown_vfs();
    return false;
  }
  if (!unmount("game/audio")) {
    shutdown_vfs();
    return false;
  }
  if (!vfs_resolve_os_path("game/audio/hit.wav", resolved,
                           sizeof(resolved)) ||
      (std::strcmp(resolved, "/game/audio/hit.wav") != 0)) {
    shutdown_vfs();
    return false;
  }
  if (!unmount("game")) {
    shutdown_vfs();
    return false;
  }

  shutdown_vfs();
  return true;
}

/// EXPECTATION: canonical_virtual_path folds separators, collapses runs
/// of them, drops "." segments and a trailing separator, keeps a scheme's
/// "//" and a single leading '/', preserves case, and refuses a path that
/// names no asset, carries a ".." segment, or will not fit whole.
bool test_canonical_virtual_path() noexcept {
  struct Accepted final {
    const char *input;
    const char *expected;
  };
  const Accepted accepted[] = {
      {"assets/coin.mesh", "assets/coin.mesh"},
      {"assets//coin.mesh", "assets/coin.mesh"},
      {"assets///props////coin.mesh", "assets/props/coin.mesh"},
      {"assets\\props\\coin.mesh", "assets/props/coin.mesh"},
      {"assets\\\\props//coin.mesh", "assets/props/coin.mesh"},
      {"assets/props/", "assets/props"},
      {"assets/props//", "assets/props"},
      // "." segments carry no information and are dropped.
      {"./assets/coin.mesh", "assets/coin.mesh"},
      {"assets/./coin.mesh", "assets/coin.mesh"},
      {"assets/props/./coin.mesh", "assets/props/coin.mesh"},
      {".///assets/.//props/./coin.mesh", "assets/props/coin.mesh"},
      {".\\assets\\coin.mesh", "assets/coin.mesh"},
      // A scheme's "//" is part of the name: collapsing it would rename
      // every built-in primitive.
      {"builtin://cube", "builtin://cube"},
      {"builtin://sphere/", "builtin://sphere"},
      {"builtin://./cube", "builtin://cube"},
      // A single leading separator is kept: an absolute-looking path is
      // not the same name as the relative one, and the jail refuses it
      // either way.
      {"/assets/coin.mesh", "/assets/coin.mesh"},
      {"//assets//coin.mesh", "/assets/coin.mesh"},
      // Case is preserved byte for byte on every platform.
      {"Assets/Props/Coin.MESH", "Assets/Props/Coin.MESH"},
  };
  for (const Accepted &row : accepted) {
    char out[kMaxVirtualPathLength] = {};
    if (!canonical_virtual_path(row.input, out, sizeof(out)) ||
        (std::strcmp(out, row.expected) != 0)) {
      std::fprintf(stderr, "FAIL: canonical('%s') = '%s', expected '%s'\n",
                   row.input, out, row.expected);
      return false;
    }
  }

  const char *refused[] = {
      // Nothing that names an asset.
      nullptr, "", "/", "//", "///", "\\", "\\\\", ".", "./", "././",
      "/./", "builtin://", "builtin://./",
      // ".." is refused rather than resolved, at every position.
      "..", "../x", "assets/../x", "assets/a/../../x", "assets/a/..",
      "assets\\a\\..\\x", "builtin://../cube",
  };
  for (const char *input : refused) {
    char out[kMaxVirtualPathLength] = {};
    if (canonical_virtual_path(input, out, sizeof(out)) || (out[0] != '\0')) {
      std::fprintf(stderr, "FAIL: canonical accepted '%s'\n",
                   (input != nullptr) ? input : "(null)");
      return false;
    }
  }

  // A path that does not fit whole is refused rather than truncated: a
  // truncated identity names a different asset.
  char tiny[8] = {};
  if (canonical_virtual_path("assets/coin.mesh", tiny, sizeof(tiny)) ||
      (tiny[0] != '\0')) {
    std::fprintf(stderr, "FAIL: canonical truncated instead of refusing\n");
    return false;
  }
  // Exactly fitting is accepted; one over is not.
  char exact[8] = {};
  if (!canonical_virtual_path("a/b/c/d", exact, sizeof(exact)) ||
      (std::strcmp(exact, "a/b/c/d") != 0)) {
    std::fprintf(stderr, "FAIL: canonical refused a path that fits whole\n");
    return false;
  }
  if (canonical_virtual_path(nullptr, nullptr, 0U)) {
    std::fprintf(stderr, "FAIL: canonical accepted a null destination\n");
    return false;
  }

  std::printf("PASS: canonical_virtual_path\n");
  return true;
}

/// A file a program has open to write is busy where the system can tell; one
/// it only reads, one it closed and one that is not there are not.
bool test_being_written() noexcept {
  const char *path = "vfs_test_being_written.bin";
  std::ofstream writer(path, std::ios::binary);
#if defined(_WIN32)
  constexpr bool kTells = true;
#else
  constexpr bool kTells = false;
#endif
  const bool during = os_file_is_being_written(path);
  writer.close();
  std::ifstream reader(path, std::ios::binary);
  const bool read = os_file_is_being_written(path);
  const bool opened = writer.good() && reader.good();
  reader.close();
  const bool after = os_file_is_being_written(path);
  static_cast<void>(std::remove(path));
  if (!opened || (during != kTells) || read || after ||
      os_file_is_being_written(path) || os_file_is_being_written(nullptr) ||
      os_file_is_being_written("") || os_file_is_being_written(".")) {
    std::fprintf(stderr, "FAIL: a file being written is told from others\n");
    return false;
  }
  std::printf("PASS: os_file_is_being_written\n");
  return true;
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!test_init_shutdown()) {
    return 1;
  }
  if (!test_mount_unmount()) {
    return 2;
  }
  if (!test_path_resolution()) {
    return 3;
  }
  if (!test_read_write_roundtrip()) {
    return 4;
  }
  if (!test_file_exists()) {
    return 5;
  }
  if (!test_mtime()) {
    return 6;
  }
  if (!test_longest_prefix_match()) {
    return 7;
  }
  if (!test_write_failure_preserves_existing()) {
    return 8;
  }
  if (!test_prefix_form_equivalence()) {
    return 9;
  }
  if (!test_prefix_remount_cycles_and_nested()) {
    return 10;
  }
  if (!test_file_size()) {
    return 11;
  }
  if (!test_mtime_subsecond()) {
    return 12;
  }
  if (!test_read_binary_bounded()) {
    return 13;
  }
  if (!test_mtime_range_conversion()) {
    return 14;
  }
  if (!test_mtime_far_future()) {
    return 15;
  }
  if (!test_canonical_virtual_path()) {
    return 16;
  }
  if (!test_being_written()) {
    return 17;
  }
  return 0;
}

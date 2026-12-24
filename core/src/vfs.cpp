// Implements vfs behavior for the Engine core engine.

#include "engine/core/vfs.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>

#include "engine/core/atomic_file.h"
#include "engine/core/logging.h"

#if defined(ENGINE_TEST_HOOKS)
#include "vfs_test_hooks.h"
#endif

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace engine::core {

namespace {

constexpr std::size_t kMaxMounts = 32U;
constexpr std::size_t kMaxPrefixLength = 64U;
constexpr std::size_t kMaxOsPathLength = 260U;
constexpr std::size_t kMaxResolvedPathLength = 512U;

struct MountEntry final {
  char prefix[kMaxPrefixLength] = {};
  char osPath[kMaxOsPathLength] = {};
  std::size_t prefixLength = 0U;
  bool active = false;
};

std::array<MountEntry, kMaxMounts> g_mounts{};
bool g_vfsInitialized = false;

// Normalize a path in-place for resolution: backslash → forward slash,
// strip a trailing slash. Deliberately does NOT collapse a run of
// separators, unlike canonical_virtual_path, and the difference is load
// bearing in both directions. A mount's OS root may be a Windows UNC
// share ("\\server\share"), where the leading "//" is the name. And a
// virtual path whose remainder after the mount prefix begins with '/' is
// refused by the jail as absolute-looking; collapsing here would turn
// that refusal into a resolution, which is a security stance to change
// deliberately rather than as a side effect of normalizing identity.
void normalize_path(char *path, std::size_t length) noexcept {
  for (std::size_t i = 0U; i < length; ++i) {
    if (path[i] == '\\') {
      path[i] = '/';
    }
  }
  if ((length > 0U) && (path[length - 1U] == '/')) {
    path[length - 1U] = '\0';
  }
}

bool is_ascii_alpha(char ch) noexcept {
  return ((ch >= 'A') && (ch <= 'Z')) || ((ch >= 'a') && (ch <= 'z'));
}

bool is_drive_designator(const char *segment) noexcept {
  return (segment != nullptr) && is_ascii_alpha(segment[0]) &&
         (segment[1] == ':');
}

// Length of a "scheme://" prefix at the start of `path`, or 0 when there
// is none. URI grammar: a letter, then letters, digits, '+', '-' or '.',
// then "://". This is what keeps "builtin://cube" intact while
// "assets//coin.mesh" collapses.
std::size_t scheme_prefix_length(const char *path) noexcept {
  if (!is_ascii_alpha(path[0])) {
    return 0U;
  }
  std::size_t index = 1U;
  while (path[index] != '\0') {
    const char ch = path[index];
    const bool schemeChar = is_ascii_alpha(ch) || ((ch >= '0') && (ch <= '9')) ||
                            (ch == '+') || (ch == '-') || (ch == '.');
    if (!schemeChar) {
      break;
    }
    ++index;
  }
  if ((path[index] == ':') && (path[index + 1U] == '/') &&
      (path[index + 2U] == '/')) {
    return index + 3U;
  }
  return 0U;
}

bool is_safe_virtual_remainder(const char *remainder) noexcept {
  if (remainder == nullptr) {
    return false;
  }
  if (remainder[0] == '\0') {
    return true;
  }
  if (remainder[0] == '/') {
    return false;
  }

  const char *segment = remainder;
  while (*segment != '\0') {
    const char *end = segment;
    while ((*end != '\0') && (*end != '/')) {
      ++end;
    }

    const auto length = static_cast<std::size_t>(end - segment);
    if (((length == 1U) && (segment[0] == '.')) ||
        ((length == 2U) && (segment[0] == '.') && (segment[1] == '.')) ||
        ((length >= 2U) && is_drive_designator(segment))) {
      return false;
    }

    if (*end == '\0') {
      break;
    }
    segment = end + 1;
  }

  return true;
}

// Resolve virtualPath to an OS path using the longest-prefix match.
// Resolves a virtual path against the longest matching mount prefix (a
// prefix matches only at a '/' or end-of-string boundary) into
// mount.osPath + '/' + remainder. Returns the number of characters
// written (excluding null) or 0 on failure.
std::size_t resolve(const char *virtualPath, char *outBuffer,
                    std::size_t capacity) noexcept {
  if ((virtualPath == nullptr) || (outBuffer == nullptr) || (capacity == 0U)) {
    return 0U;
  }

  char normalizedVirtual[kMaxResolvedPathLength] = {};
  const std::size_t vpLen = std::strlen(virtualPath);
  if (vpLen >= kMaxResolvedPathLength) {
    return 0U;
  }
  std::memcpy(normalizedVirtual, virtualPath, vpLen + 1U);
  normalize_path(normalizedVirtual, vpLen);

  const MountEntry *bestMount = nullptr;
  std::size_t bestPrefixLen = 0U;

  for (const auto &entry : g_mounts) {
    if (!entry.active) {
      continue;
    }
    if (entry.prefixLength > vpLen) {
      continue;
    }
    if (std::strncmp(normalizedVirtual, entry.prefix, entry.prefixLength) !=
        0) {
      continue;
    }
    if ((entry.prefixLength < vpLen) &&
        (normalizedVirtual[entry.prefixLength] != '/')) {
      continue;
    }
    if (entry.prefixLength > bestPrefixLen) {
      bestPrefixLen = entry.prefixLength;
      bestMount = &entry;
    }
  }

  if (bestMount == nullptr) {
    return 0U;
  }

  const char *remainder = normalizedVirtual + bestPrefixLen;
  if ((remainder[0] == '/') && (remainder[1] != '\0')) {
    ++remainder;
  } else if (remainder[0] == '/') {
    remainder = "";
  }

  if (!is_safe_virtual_remainder(remainder)) {
    return 0U;
  }

  const std::size_t osLen = std::strlen(bestMount->osPath);
  const std::size_t remLen = std::strlen(remainder);
  const bool needSlash = (remLen > 0U);
  const std::size_t totalLen = osLen + (needSlash ? 1U : 0U) + remLen;

  if ((totalLen + 1U) > capacity) {
    return 0U;
  }

  std::memcpy(outBuffer, bestMount->osPath, osLen);
  if (needSlash) {
    outBuffer[osLen] = '/';
    std::memcpy(outBuffer + osLen + 1U, remainder, remLen);
  }
  outBuffer[totalLen] = '\0';
  return totalLen;
}

// Canonicalizes a caller-supplied mount prefix into `out` so equality
// comparisons see the same form the mount table stores.
bool canonicalize_prefix(const char *virtualPrefix,
                         char (&out)[kMaxPrefixLength]) noexcept {
  if (virtualPrefix == nullptr) {
    return false;
  }
  const std::size_t rawLen = std::strlen(virtualPrefix);
  if ((rawLen == 0U) || (rawLen >= kMaxPrefixLength)) {
    return false;
  }
  std::memcpy(out, virtualPrefix, rawLen + 1U);
  normalize_path(out, rawLen);
  return out[0] != '\0';
}

} // namespace

/// Initializes the owning system for vfs.
bool initialize_vfs() noexcept {
  if (g_vfsInitialized) {
    return true;
  }
  for (auto &entry : g_mounts) {
    entry = MountEntry{};
  }
  g_vfsInitialized = true;
  log_message(LogLevel::Trace, "vfs", "VFS initialized");
  return true;
}

/// Shuts down the owning system for vfs.
void shutdown_vfs() noexcept {
  if (!g_vfsInitialized) {
    return;
  }
  for (auto &entry : g_mounts) {
    entry = MountEntry{};
  }
  g_vfsInitialized = false;
}

bool mount(const char *virtualPrefix, const char *osDirectoryPath) noexcept {
  if (osDirectoryPath == nullptr) {
    return false;
  }
  const std::size_t osLen = std::strlen(osDirectoryPath);
  if ((osLen == 0U) || (osLen >= kMaxOsPathLength)) {
    return false;
  }
  char normalizedPrefix[kMaxPrefixLength] = {};
  if (!canonicalize_prefix(virtualPrefix, normalizedPrefix)) {
    return false;
  }
  const std::size_t prefixLen = std::strlen(normalizedPrefix);

  for (auto &entry : g_mounts) {
    if (entry.active && (std::strcmp(entry.prefix, normalizedPrefix) == 0)) {
      std::memcpy(entry.osPath, osDirectoryPath, osLen + 1U);
      normalize_path(entry.osPath, osLen);
      log_message(LogLevel::Trace, "vfs", "remounted prefix");
      return true;
    }
  }

  for (auto &entry : g_mounts) {
    if (!entry.active) {
      std::memcpy(entry.prefix, normalizedPrefix, prefixLen + 1U);
      entry.prefixLength = prefixLen;
      std::memcpy(entry.osPath, osDirectoryPath, osLen + 1U);
      normalize_path(entry.osPath, osLen);
      entry.active = true;
      log_message(LogLevel::Trace, "vfs", "mounted prefix");
      return true;
    }
  }

  log_message(LogLevel::Error, "vfs", "mount table full");
  return false;
}

#if defined(ENGINE_TEST_HOOKS)
bool unmount(const char *virtualPrefix) noexcept {
  char normalizedPrefix[kMaxPrefixLength] = {};
  if (!canonicalize_prefix(virtualPrefix, normalizedPrefix)) {
    return false;
  }
  for (auto &entry : g_mounts) {
    if (entry.active && (std::strcmp(entry.prefix, normalizedPrefix) == 0)) {
      entry = MountEntry{};
      return true;
    }
  }
  return false;
}
#endif

bool canonical_virtual_path(const char *virtualPath, char *out,
                            std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  if (virtualPath == nullptr) {
    return false;
  }

  // Fold separators once up front so the segment walk below sees a
  // single spelling. A path too long to fold is too long to be an
  // identity and is refused rather than truncated.
  char folded[kMaxVirtualPathLength] = {};
  std::size_t foldedLength = 0U;
  for (const char *cursor = virtualPath; *cursor != '\0'; ++cursor) {
    if ((foldedLength + 1U) >= sizeof(folded)) {
      return false;
    }
    folded[foldedLength] = (*cursor == '\\') ? '/' : *cursor;
    ++foldedLength;
  }

  std::size_t written = 0U;
  const char *cursor = folded;

  // A scheme's "//" is part of the name ("builtin://cube"), so the whole
  // "scheme://" is copied through and only the remainder is canonicalized.
  const std::size_t schemeLength = scheme_prefix_length(folded);
  if (schemeLength > 0U) {
    if (schemeLength >= capacity) {
      return false;
    }
    std::memcpy(out, folded, schemeLength);
    written = schemeLength;
    cursor = folded + schemeLength;
  } else if (folded[0] == '/') {
    // An absolute-looking path keeps its single leading separator: it is
    // not the same name as the relative spelling, and the jail refuses it
    // either way.
    if (capacity < 2U) {
      return false;
    }
    out[0] = '/';
    written = 1U;
    while (*cursor == '/') {
      ++cursor;
    }
  }

  bool bodyEmpty = true;
  while (*cursor != '\0') {
    const char *end = cursor;
    while ((*end != '\0') && (*end != '/')) {
      ++end;
    }
    const std::size_t length = static_cast<std::size_t>(end - cursor);

    if (length == 0U) {
      // A run of separators: "assets//x" names what "assets/x" names.
    } else if ((length == 1U) && (cursor[0] == '.')) {
      // "." names the directory it sits in, so it carries no information.
    } else if ((length == 2U) && (cursor[0] == '.') && (cursor[1] == '.')) {
      // ".." is refused, not resolved. An identity must not depend on
      // where it was written from, and resolving it here would let a
      // caller spell a path that then passes vfs_path_is_jailed.
      out[0] = '\0';
      return false;
    } else {
      const bool needSeparator =
          !bodyEmpty || ((written > 0U) && (out[written - 1U] != '/'));
      if ((written + (needSeparator ? 1U : 0U) + length) >= capacity) {
        out[0] = '\0';
        return false;
      }
      if (needSeparator) {
        out[written] = '/';
        ++written;
      }
      std::memcpy(out + written, cursor, length);
      written += length;
      bodyEmpty = false;
    }

    if (*end == '\0') {
      break;
    }
    cursor = end + 1;
  }

  // Nothing but separators, dots or a bare scheme names no asset.
  if (bodyEmpty) {
    out[0] = '\0';
    return false;
  }
  out[written] = '\0';
  return true;
}

/// Rejects absolute paths, backslashes, drive designators, and ".."
/// segments so a script-supplied path can never address outside the jail.
bool vfs_path_is_jailed(const char *virtualPath) noexcept {
  if ((virtualPath == nullptr) || (virtualPath[0] == '\0') ||
      (virtualPath[0] == '/') || (std::strchr(virtualPath, '\\') != nullptr) ||
      (std::strchr(virtualPath, ':') != nullptr)) {
    return false;
  }
  const char *segment = virtualPath;
  while (segment != nullptr) {
    if ((segment[0] == '.') && (segment[1] == '.') &&
        ((segment[2] == '/') || (segment[2] == '\0'))) {
      return false;
    }
    const char *slash = std::strchr(segment, '/');
    segment = (slash != nullptr) ? (slash + 1) : nullptr;
  }
  return true;
}

bool vfs_file_exists(const char *virtualPath) noexcept {
  char osPath[kMaxResolvedPathLength] = {};
  if (resolve(virtualPath, osPath, sizeof(osPath)) == 0U) {
    return false;
  }
#if defined(_WIN32)
  const DWORD attrs = GetFileAttributesA(osPath);
  return (attrs != INVALID_FILE_ATTRIBUTES) &&
         ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0U);
#else
  struct stat st{};
  return (stat(osPath, &st) == 0) && ((st.st_mode & S_IFREG) != 0);
#endif
}

bool vfs_directory_exists(const char *virtualPath) noexcept {
  char osPath[kMaxResolvedPathLength] = {};
  if (resolve(virtualPath, osPath, sizeof(osPath)) == 0U) {
    return false;
  }
  return os_directory_exists(osPath);
}

bool os_directory_exists(const char *osPath) noexcept {
  if ((osPath == nullptr) || (osPath[0] == '\0')) {
    return false;
  }
#if defined(_WIN32)
  const DWORD attrs = GetFileAttributesA(osPath);
  return (attrs != INVALID_FILE_ATTRIBUTES) &&
         ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0U);
#else
  struct stat st {};
  return (stat(osPath, &st) == 0) && S_ISDIR(st.st_mode);
#endif
}

bool os_file_exists(const char *osPath) noexcept {
  if ((osPath == nullptr) || (osPath[0] == '\0')) {
    return false;
  }
#if defined(_WIN32)
  const DWORD attrs = GetFileAttributesA(osPath);
  return (attrs != INVALID_FILE_ATTRIBUTES) &&
         ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0U);
#else
  struct stat st {};
  return (stat(osPath, &st) == 0) && !S_ISDIR(st.st_mode);
#endif
}

bool os_file_is_being_written(const char *osPath) noexcept {
#if defined(_WIN32)
  if ((osPath == nullptr) || (osPath[0] == '\0')) {
    return false;
  }
  // Asking for a handle that lets nobody write is refused while anybody has
  // one to write with.
  const HANDLE file =
      CreateFileA(osPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return GetLastError() == ERROR_SHARING_VIOLATION;
  }
  static_cast<void>(CloseHandle(file));
  return false;
#else
  static_cast<void>(osPath);
  return false;
#endif
}

bool vfs_file_size(const char *virtualPath, std::uint64_t *outSize) noexcept {
  if (outSize == nullptr) {
    return false;
  }
  char osPath[kMaxResolvedPathLength] = {};
  if (resolve(virtualPath, osPath, sizeof(osPath)) == 0U) {
    return false;
  }
#if defined(_WIN32)
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (GetFileAttributesExA(osPath, GetFileExInfoStandard, &data) == 0) {
    return false;
  }
  if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) {
    return false;
  }
  *outSize = (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32U) |
             static_cast<std::uint64_t>(data.nFileSizeLow);
  return true;
#else
  struct stat st{};
  if ((stat(osPath, &st) != 0) || ((st.st_mode & S_IFREG) == 0)) {
    return false;
  }
  *outSize = static_cast<std::uint64_t>(st.st_size);
  return true;
#endif
}

Status vfs_read_binary_bounded(const char *virtualPath, std::uint64_t maxBytes,
                               void **outData, std::size_t *outSize) noexcept {
  if ((outData == nullptr) || (outSize == nullptr)) {
    return Status::fail(FailureKind::InvalidArgument);
  }
  *outData = nullptr;
  *outSize = 0U;

  char osPath[kMaxResolvedPathLength] = {};
  if (resolve(virtualPath, osPath, sizeof(osPath)) == 0U) {
    return Status::fail(FailureKind::NotFound);
  }

  FILE *file = nullptr;
#if defined(_WIN32)
  if (fopen_s(&file, osPath, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(osPath, "rb");
#endif
  if (file == nullptr) {
    return Status::fail(FailureKind::NotFound);
  }

  // The size comes from the handle the read below consumes, so a file
  // replaced or grown after an earlier metadata check cannot slip a
  // larger allocation past the bound: what is measured here is what is
  // allocated and read.
  if (std::fseek(file, 0, SEEK_END) != 0) {
    std::fclose(file);
    return Status::fail(FailureKind::IoFailed);
  }
  const long fileSize = std::ftell(file);
  if (fileSize < 0) {
    std::fclose(file);
    return Status::fail(FailureKind::IoFailed);
  }
  if (std::fseek(file, 0, SEEK_SET) != 0) {
    std::fclose(file);
    return Status::fail(FailureKind::IoFailed);
  }

  const auto size = static_cast<std::size_t>(fileSize);
  if (static_cast<std::uint64_t>(size) > maxBytes) {
    std::fclose(file);
    *outSize = size;
    return Status::fail(FailureKind::CapacityExhausted);
  }
  auto *buffer = new (std::nothrow) std::byte[size];
  if (buffer == nullptr) {
    std::fclose(file);
    return Status::fail(FailureKind::IoFailed);
  }

  if (size > 0U) {
    const std::size_t bytesRead = std::fread(buffer, 1U, size, file);
    if (bytesRead != size) {
      delete[] buffer;
      std::fclose(file);
      return Status::fail(FailureKind::IoFailed);
    }
  }

  std::fclose(file);
  *outData = buffer;
  *outSize = size;
  return Status::ok();
}

Status vfs_read_binary(const char *virtualPath, void **outData,
                       std::size_t *outSize) noexcept {
  return vfs_read_binary_bounded(virtualPath, UINT64_MAX, outData, outSize);
}

Status vfs_read_text(const char *virtualPath, char **outText,
                     std::size_t *outSize) noexcept {
  if ((outText == nullptr) || (outSize == nullptr)) {
    return Status::fail(FailureKind::InvalidArgument);
  }

  void *rawData = nullptr;
  std::size_t rawSize = 0U;
  const Status read = vfs_read_binary(virtualPath, &rawData, &rawSize);
  if (!read) {
    return read;
  }

  // Re-allocate with null terminator using the same allocation type used by
  // vfs_read_binary so vfs_free() always matches allocation/deallocation.
  auto *textBufferBytes = new (std::nothrow) std::byte[rawSize + 1U];
  if (textBufferBytes == nullptr) {
    vfs_free(rawData);
    return Status::fail(FailureKind::IoFailed);
  }

  auto *textBuffer = reinterpret_cast<char *>(textBufferBytes);

  std::memcpy(textBuffer, rawData, rawSize);
  textBuffer[rawSize] = '\0';
  vfs_free(rawData);

  *outText = textBuffer;
  *outSize = rawSize;
  return Status::ok();
}

bool vfs_write_binary(const char *virtualPath, const void *data,
                      std::size_t size) noexcept {
  if ((data == nullptr) && (size > 0U)) {
    return false;
  }

  char osPath[kMaxResolvedPathLength] = {};
  if (resolve(virtualPath, osPath, sizeof(osPath)) == 0U) {
    return false;
  }

  AtomicFileWriter writer{};
  if (!writer.begin(osPath)) {
    return false;
  }
  if ((size > 0U) && !writer.write(data, size)) {
    return false;
  }
  return writer.commit();
}

bool vfs_write_text(const char *virtualPath, const char *text,
                    std::size_t size) noexcept {
  return vfs_write_binary(virtualPath, text, size);
}

void vfs_free(void *buffer) noexcept {
  delete[] static_cast<std::byte *>(buffer);
}

std::int64_t file_time_ns_from_unix(std::int64_t seconds,
                                    std::int64_t nanoseconds) noexcept {
  constexpr std::int64_t kNsPerSecond = 1000000000LL;
  constexpr std::int64_t kMaxNs = std::numeric_limits<std::int64_t>::max();
  constexpr std::int64_t kMinNs = std::numeric_limits<std::int64_t>::min();
  // Whole seconds carried by the nanosecond field move into the second
  // count first, leaving a remainder in [0, 1e9), so the bound checks
  // below compare against the exact edge second and its remainder.
  std::int64_t carry = nanoseconds / kNsPerSecond;
  std::int64_t remainder = nanoseconds % kNsPerSecond;
  if (remainder < 0) {
    remainder += kNsPerSecond;
    carry -= 1;
  }
  if ((carry > 0) && (seconds > (kMaxNs - carry))) {
    return kMaxNs;
  }
  if ((carry < 0) && (seconds < (kMinNs - carry))) {
    return kMinNs;
  }
  seconds += carry;

  // Positive edge: the last whole second in range and the remainder that
  // still fits inside it.
  constexpr std::int64_t kMaxWholeSeconds = kMaxNs / kNsPerSecond;
  constexpr std::int64_t kMaxEdgeRemainder = kMaxNs % kNsPerSecond;
  if ((seconds > kMaxWholeSeconds) ||
      ((seconds == kMaxWholeSeconds) && (remainder > kMaxEdgeRemainder))) {
    return kMaxNs;
  }
  // Negative edge: integer division truncates toward zero, so the second
  // below the truncated floor is still partly in range once the remainder
  // reaches the gap between that floor and INT64_MIN.
  constexpr std::int64_t kMinWholeSeconds = kMinNs / kNsPerSecond;
  constexpr std::int64_t kMinEdgeRemainder =
      kNsPerSecond - ((kMinWholeSeconds * kNsPerSecond) - kMinNs);
  if (seconds < (kMinWholeSeconds - 1)) {
    return kMinNs;
  }
  if (seconds == (kMinWholeSeconds - 1)) {
    return (remainder < kMinEdgeRemainder)
               ? kMinNs
               : kMinNs + (remainder - kMinEdgeRemainder);
  }
  return (seconds * kNsPerSecond) + remainder;
}

std::int64_t file_time_ns_from_filetime(std::uint64_t ticks) noexcept {
  // FILETIME counts 100 ns intervals since 1601; rebased to the Unix epoch
  // before scaling, because 2^63 ns is only 292 years and a present-day
  // date measured from 1601 overflows once multiplied by 100.
  constexpr std::uint64_t kUnixEpochInFileTimeTicks = 116444736000000000ULL;
  constexpr std::uint64_t kNsPerTick = 100U;
  constexpr std::int64_t kMaxNs = std::numeric_limits<std::int64_t>::max();
  constexpr std::int64_t kMinNs = std::numeric_limits<std::int64_t>::min();
  if (ticks >= kUnixEpochInFileTimeTicks) {
    const std::uint64_t sinceEpoch = ticks - kUnixEpochInFileTimeTicks;
    if (sinceEpoch > (static_cast<std::uint64_t>(kMaxNs) / kNsPerTick)) {
      return kMaxNs;
    }
    return static_cast<std::int64_t>(sinceEpoch * kNsPerTick);
  }
  // Before 1970: the magnitude below INT64_MIN is one more than INT64_MAX,
  // so the tick budget is computed from the positive side and the result
  // negated only after the scaling is known to fit.
  const std::uint64_t beforeEpoch = kUnixEpochInFileTimeTicks - ticks;
  constexpr std::uint64_t kMaxTicksBeforeEpoch =
      (static_cast<std::uint64_t>(kMaxNs) + 1U) / kNsPerTick;
  if (beforeEpoch > kMaxTicksBeforeEpoch) {
    return kMinNs;
  }
  return -static_cast<std::int64_t>(beforeEpoch * kNsPerTick);
}

std::int64_t file_mtime_ns(const char *osPath) noexcept {
  if ((osPath == nullptr) || (osPath[0] == '\0')) {
    return 0;
  }
#if defined(_WIN32)
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (GetFileAttributesExA(osPath, GetFileExInfoStandard, &data) == 0) {
    return 0;
  }
  ULARGE_INTEGER ticks{};
  ticks.LowPart = data.ftLastWriteTime.dwLowDateTime;
  ticks.HighPart = data.ftLastWriteTime.dwHighDateTime;
  return file_time_ns_from_filetime(ticks.QuadPart);
#else
  struct stat st{};
  if (stat(osPath, &st) != 0) {
    return 0;
  }
#if defined(__APPLE__)
  const timespec &modified = st.st_mtimespec;
#else
  const timespec &modified = st.st_mtim;
#endif
  return file_time_ns_from_unix(static_cast<std::int64_t>(modified.tv_sec),
                                static_cast<std::int64_t>(modified.tv_nsec));
#endif
}

std::int64_t vfs_file_mtime(const char *virtualPath) noexcept {
  char osPath[kMaxResolvedPathLength] = {};
  if (resolve(virtualPath, osPath, sizeof(osPath)) == 0U) {
    return 0;
  }
  return file_mtime_ns(osPath);
}

bool vfs_resolve_os_path(const char *virtualPath, char *outBuffer,
                         std::size_t bufferCapacity) noexcept {
  return resolve(virtualPath, outBuffer, bufferCapacity) > 0U;
}

} // namespace engine::core

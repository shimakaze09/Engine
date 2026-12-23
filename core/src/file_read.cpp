// Implements the shared file readers for the Engine core: whole files into a
// fixed buffer or into one made for them, file prefixes and content
// fingerprints.

#include "engine/core/file_read.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <utility>

#include <sys/stat.h>

#include "engine/core/hash.h"

namespace engine::core {

namespace {

/// Portable read-mode open that reports why an open failed: only ENOENT is
/// an absence; every other failure — permissions, a sharing violation,
/// descriptor exhaustion — is a fault, because the file may still be good
/// on disk. The CRT reports which: POSIX through errno, fopen_s through its
/// errno_t return.
std::FILE *open_file_for_read(const char *path,
                              FileReadResult *outFailure) noexcept {
  std::FILE *file = nullptr;
#ifdef _WIN32
  const errno_t openError = fopen_s(&file, path, "rb");
  if (openError != 0) {
    file = nullptr;
    *outFailure = (openError == ENOENT) ? FileReadResult::Absent
                                        : FileReadResult::Unreadable;
  }
#else
  errno = 0;
  file = std::fopen(path, "rb");
  if (file == nullptr) {
    *outFailure =
        (errno == ENOENT) ? FileReadResult::Absent : FileReadResult::Unreadable;
  }
#endif
  return file;
}

/// The size of the regular file at `path`, asked of the file system rather
/// than an open file, since opening a FIFO waits for its writer. Unreadable
/// for anything else there.
FileReadResult regular_file_size(const char *path,
                                 std::uint64_t *outSize) noexcept {
  errno = 0;
#ifdef _WIN32
  struct _stat64 status{};
  const bool found = _stat64(path, &status) == 0;
  const bool regular = (status.st_mode & _S_IFMT) == _S_IFREG;
#else
  struct stat status{};
  const bool found = stat(path, &status) == 0;
  const bool regular = S_ISREG(status.st_mode);
#endif
  if (!found) {
    return (errno == ENOENT) ? FileReadResult::Absent
                             : FileReadResult::Unreadable;
  }
  if (!regular) {
    return FileReadResult::Unreadable;
  }
  *outSize = static_cast<std::uint64_t>(status.st_size);
  return FileReadResult::Ok;
}

/// Continues the 64-bit FNV-1a `hash` over the `size` bytes at `data`.
std::uint64_t append_bytes(std::uint64_t hash, const unsigned char *data,
                           std::size_t size) noexcept {
  for (std::size_t i = 0U; i < size; ++i) {
    hash = fnv1a_64_append(hash, data[i]);
  }
  return hash;
}

} // namespace

FileReadResult read_whole_file(const char *path, char *out,
                               std::size_t capacity,
                               std::size_t *outSize) noexcept {
  if ((path == nullptr) || (out == nullptr) || (capacity == 0U)) {
    return FileReadResult::Unreadable;
  }

  FileReadResult openFailure = FileReadResult::Absent;
  std::FILE *file = open_file_for_read(path, &openFailure);
  if (file == nullptr) {
    return openFailure;
  }

  const std::size_t readCount = std::fread(out, 1U, capacity - 1U, file);
  // The extra-byte probe distinguishes a file that exactly fills the buffer
  // from one that overflows it; a stream error also returns EOF from fgetc,
  // which is why the ferror check below outranks the overflow flag.
  const bool overflow = std::fgetc(file) != EOF;
  const bool hitError = std::ferror(file) != 0;
  static_cast<void>(std::fclose(file));
  if (hitError) {
    return FileReadResult::Unreadable;
  }
  if (overflow) {
    return FileReadResult::TooLarge;
  }
  out[readCount] = '\0';
  if (outSize != nullptr) {
    *outSize = readCount;
  }
  return FileReadResult::Ok;
}

FileReadResult read_whole_file(const char *path, NothrowBuffer<char> *out,
                               std::size_t *outSize) noexcept {
  if (out == nullptr) {
    return FileReadResult::Unreadable;
  }
  out->clear();
  if (path == nullptr) {
    return FileReadResult::Unreadable;
  }
  std::uint64_t fileSize = 0U;
  const FileReadResult measured = regular_file_size(path, &fileSize);
  if (measured != FileReadResult::Ok) {
    return measured;
  }
  // allocate() zeroes what it gives, which leaves the terminator.
  NothrowBuffer<char> text{};
  if ((fileSize >= std::numeric_limits<std::size_t>::max()) ||
      !text.allocate(static_cast<std::size_t>(fileSize) + 1U)) {
    return FileReadResult::TooLarge;
  }
  FileReadResult openFailure = FileReadResult::Absent;
  std::FILE *file = open_file_for_read(path, &openFailure);
  if (file == nullptr) {
    return openFailure;
  }
  const std::size_t size = text.size() - 1U;
  const bool whole = (std::fread(text.data(), 1U, size, file) == size) &&
                     (std::fgetc(file) == EOF) && (std::ferror(file) == 0);
  static_cast<void>(std::fclose(file));
  if (!whole) {
    return FileReadResult::Unreadable;
  }
  *out = std::move(text);
  if (outSize != nullptr) {
    *outSize = size;
  }
  return FileReadResult::Ok;
}

FileReadResult read_file_prefix(const char *path, char *out,
                                std::size_t capacity,
                                std::size_t *outSize) noexcept {
  if ((path == nullptr) || (out == nullptr) || (capacity == 0U)) {
    return FileReadResult::Unreadable;
  }
  FileReadResult openFailure = FileReadResult::Absent;
  std::FILE *file = open_file_for_read(path, &openFailure);
  if (file == nullptr) {
    return openFailure;
  }
  const std::size_t readCount = std::fread(out, 1U, capacity - 1U, file);
  const bool hitError = std::ferror(file) != 0;
  static_cast<void>(std::fclose(file));
  if (hitError) {
    return FileReadResult::Unreadable;
  }
  out[readCount] = '\0';
  if (outSize != nullptr) {
    *outSize = readCount;
  }
  return FileReadResult::Ok;
}

FileReadResult file_fingerprint(const char *path,
                                FileFingerprint *out) noexcept {
  if ((path == nullptr) || (out == nullptr)) {
    return FileReadResult::Unreadable;
  }
  *out = FileFingerprint{};
  FileReadResult openFailure = FileReadResult::Absent;
  std::FILE *file = open_file_for_read(path, &openFailure);
  if (file == nullptr) {
    return openFailure;
  }
  std::uint64_t hash = kFnv1a64Offset;
  std::uint64_t size = 0U;
  unsigned char chunk[4096];
  for (;;) {
    const std::size_t count = std::fread(chunk, 1U, sizeof(chunk), file);
    hash = append_bytes(hash, chunk, count);
    size += count;
    if (count < sizeof(chunk)) {
      break;
    }
  }
  const bool hitError = std::ferror(file) != 0;
  static_cast<void>(std::fclose(file));
  if (hitError) {
    return FileReadResult::Unreadable;
  }
  out->exists = true;
  out->size = size;
  out->hash = hash;
  return FileReadResult::Ok;
}

FileFingerprint bytes_fingerprint(const void *data, std::size_t size) noexcept {
  FileFingerprint fingerprint{};
  fingerprint.exists = true;
  fingerprint.size = size;
  fingerprint.hash = append_bytes(
      kFnv1a64Offset, static_cast<const unsigned char *>(data), size);
  return fingerprint;
}

} // namespace engine::core

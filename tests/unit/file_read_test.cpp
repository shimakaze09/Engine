// Verifies core::read_whole_file's outcome contract (issue #321): Ok versus
// the ordinary Absent case versus the two fault classes (Unreadable,
// TooLarge) that persisting callers must never mistake for "no stored file";
// that its form for a file of any size reads one whole whatever it holds, and
// neither waits for what is no regular file nor returns a part of it;
// core::read_file_prefix, which reads the start of a file and nothing more;
// and that core::bytes_fingerprint gives contents held in memory the
// fingerprint core::file_fingerprint gives a file holding them.

#include "engine/core/file_read.h"
#include "../test_harness.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "engine/core/nothrow_buffer.h"

namespace {

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// Writes `size` bytes of 'a' to the path; false on any short write. The
/// open is guarded per CRT: the Windows lanes build with /W4 /WX, where a
/// bare fopen is a deprecation error.
bool write_bytes(const std::filesystem::path &path, std::size_t size) {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path.string().c_str(), "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path.string().c_str(), "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  bool ok = true;
  for (std::size_t i = 0U; i < size; ++i) {
    if (std::fputc('a', file) == EOF) {
      ok = false;
      break;
    }
  }
  std::fclose(file);
  return ok;
}

/// The fingerprint of the same bytes in memory and in a file: at the
/// 4096-byte chunk a file is read by, on either side of it, and for
/// nothing at all.
void check_fingerprints(const std::filesystem::path &root) {
  using engine::core::bytes_fingerprint;
  using engine::core::file_fingerprint;
  using engine::core::FileFingerprint;
  using engine::core::FileReadResult;
  const std::string path = (root / "fingerprint.bin").string();
  for (const std::size_t size : {0U, 1U, 4095U, 4096U, 4097U, 10000U}) {
    const std::string bytes(size, 'a');
    FileFingerprint inFile{};
    check(write_bytes(path, size) &&
              (file_fingerprint(path.c_str(), &inFile) == FileReadResult::Ok) &&
              (bytes_fingerprint(bytes.data(), size) == inFile),
          ("bytes match the file holding them, size " + std::to_string(size))
              .c_str());
  }
  const FileFingerprint empty = bytes_fingerprint(nullptr, 0U);
  check(empty.exists && (empty.size == 0U) && !(empty == FileFingerprint{}),
        "no bytes are an empty file, not an absent one");
  check(!(bytes_fingerprint("abc", 3U) == bytes_fingerprint("abd", 3U)) &&
            !(bytes_fingerprint("abc", 3U) == bytes_fingerprint("abc", 2U)),
        "a changed byte and a missing one each change the fingerprint");
}

/// The reader of a file of any size: its bytes and a terminator, whatever they
/// are and however many, and nothing for what cannot be read whole.
void check_any_size(const std::filesystem::path &root) {
  using engine::core::FileReadResult;
  using engine::core::NothrowBuffer;
  using engine::core::read_whole_file;
  const std::string path = (root / "any_size.bin").string();
  for (const std::size_t size : {0U, 1U, 4096U, 1200000U}) {
    std::string bytes(size, 'a');
    if (size >= 4U) {
      // A NUL, a CR LF and the byte Windows once took for the end of a text.
      bytes.replace(0U, 4U, std::string("\0\r\n\x1a", 4U));
    }
    std::ofstream(path, std::ios::binary) << bytes;
    NothrowBuffer<char> read{};
    std::size_t count = 99U;
    check(
        (read_whole_file(path.c_str(), &read, &count) == FileReadResult::Ok) &&
            (count == size) && (read.size() == (size + 1U)) &&
            (std::string(read.data(), count) == bytes) && (read[size] == '\0'),
        ("read whole and terminated, size " + std::to_string(size)).c_str());
  }
  NothrowBuffer<char> read{};
  std::size_t count = 7U;
  const auto refuses = [&read, &count](const char *what,
                                       FileReadResult expected) {
    return read.assign("old", 3U) &&
           (read_whole_file(what, &read, &count) == expected) && read.empty() &&
           (count == 7U);
  };
  check(
      refuses((root / "missing.bin").string().c_str(), FileReadResult::Absent),
      "a missing file is Absent, and leaves nothing of the last one");
  check(refuses(root.string().c_str(), FileReadResult::Unreadable) &&
            refuses(nullptr, FileReadResult::Unreadable),
        "a folder, and no path, are Unreadable");
  check(
      (read_whole_file(path.c_str(),
                       static_cast<NothrowBuffer<char> *>(nullptr),
                       &count) == FileReadResult::Unreadable) &&
          (read_whole_file(path.c_str(), &read, nullptr) == FileReadResult::Ok),
      "it needs a buffer, and no count");
#ifndef _WIN32
  // Reading one waits for whoever writes to it, and nobody does.
  const std::string fifo = (root / "fifo").string();
  check((::mkfifo(fifo.c_str(), 0600) == 0) &&
            refuses(fifo.c_str(), FileReadResult::Unreadable),
        "a FIFO is Unreadable at once");
#endif
}

} // namespace

/// Runs this executable or test program.
int main() {
  namespace fs = std::filesystem;
  const fs::path root = fs::temp_directory_path() / "engine_file_read_test";
  std::error_code ec{};
  fs::remove_all(root, ec);
  if (!fs::create_directories(root, ec) || ec) {
    std::fprintf(stderr, "FAIL: could not create test directory\n");
    return 1;
  }

  using engine::core::FileReadResult;
  using engine::core::read_whole_file;

  char buffer[16] = {};
  std::size_t size = 0U;

  // Ok: content, reported size, and NUL termination.
  const fs::path okPath = root / "ok.txt";
  check(write_bytes(okPath, 5U), "write ok fixture");
  check(read_whole_file(okPath.string().c_str(), buffer, sizeof(buffer),
                        &size) == FileReadResult::Ok,
        "short file reads Ok");
  check(size == 5U, "reported size matches content");
  check(std::strcmp(buffer, "aaaaa") == 0, "content NUL-terminated");
  check(read_whole_file(okPath.string().c_str(), buffer, sizeof(buffer),
                        nullptr) == FileReadResult::Ok,
        "null outSize tolerated");

  // Ok boundary: exactly capacity - 1 bytes still fits...
  const fs::path fitPath = root / "fit.txt";
  check(write_bytes(fitPath, sizeof(buffer) - 1U), "write fit fixture");
  check(read_whole_file(fitPath.string().c_str(), buffer, sizeof(buffer),
                        &size) == FileReadResult::Ok,
        "capacity-1 bytes read Ok");
  check(size == sizeof(buffer) - 1U, "boundary size reported");

  // ...and one more byte is TooLarge, with the buffer's stored bytes not
  // reported as a shorter successful read.
  const fs::path bigPath = root / "big.txt";
  check(write_bytes(bigPath, sizeof(buffer)), "write big fixture");
  check(read_whole_file(bigPath.string().c_str(), buffer, sizeof(buffer),
                        &size) == FileReadResult::TooLarge,
        "capacity bytes read TooLarge");

  // Empty file is Ok with size zero — the fresh-but-touched profile case.
  const fs::path emptyPath = root / "empty.txt";
  check(write_bytes(emptyPath, 0U), "write empty fixture");
  size = 99U;
  check(read_whole_file(emptyPath.string().c_str(), buffer, sizeof(buffer),
                        &size) == FileReadResult::Ok,
        "empty file reads Ok");
  check(size == 0U, "empty file reports size zero");

  // Absent: ENOENT and nothing else.
  const fs::path missingPath = root / "missing.txt";
  check(read_whole_file(missingPath.string().c_str(), buffer, sizeof(buffer),
                        &size) == FileReadResult::Absent,
        "missing file reads Absent");

  // A directory at the path is a fault, not an absence: POSIX opens it and
  // fails the read (EISDIR), Windows refuses the open with a non-ENOENT
  // error — Unreadable either way, and unlike permission bits this
  // injection holds under any uid.
  const fs::path dirPath = root / "actually_a_directory";
  check(fs::create_directory(dirPath, ec) && !ec, "create directory fixture");
  check(read_whole_file(dirPath.string().c_str(), buffer, sizeof(buffer),
                        &size) == FileReadResult::Unreadable,
        "directory at the path reads Unreadable");

  // Invalid arguments are faults, never absences.
  check(read_whole_file(nullptr, buffer, sizeof(buffer), &size) ==
            FileReadResult::Unreadable,
        "null path is Unreadable");
  check(read_whole_file(okPath.string().c_str(), nullptr, sizeof(buffer),
                        &size) == FileReadResult::Unreadable,
        "null buffer is Unreadable");
  check(read_whole_file(okPath.string().c_str(), buffer, 0U, &size) ==
            FileReadResult::Unreadable,
        "zero capacity is Unreadable");

  // capacity == 1 holds only a terminator: an empty file fits, one byte
  // does not.
  check(read_whole_file(emptyPath.string().c_str(), buffer, 1U, &size) ==
            FileReadResult::Ok,
        "empty file fits capacity one");
  check(read_whole_file(okPath.string().c_str(), buffer, 1U, &size) ==
            FileReadResult::TooLarge,
        "nonempty file overflows capacity one");

  // A prefix read takes the start of a longer file and says Ok, takes a
  // short file whole, and reports absence and faults as the whole read.
  using engine::core::read_file_prefix;
  char prefix[4] = {};
  check(read_file_prefix(bigPath.string().c_str(), prefix, sizeof(prefix),
                         &size) == FileReadResult::Ok,
        "a prefix of a longer file reads Ok");
  check((size == 3U) && (std::strcmp(prefix, "aaa") == 0),
        "the prefix is capacity - 1 bytes, NUL-terminated");
  check(read_file_prefix(emptyPath.string().c_str(), prefix, sizeof(prefix),
                         &size) == FileReadResult::Ok &&
            (size == 0U),
        "an empty file's prefix is empty");
  check(read_file_prefix(missingPath.string().c_str(), prefix, sizeof(prefix),
                         &size) == FileReadResult::Absent,
        "a missing file's prefix reads Absent");
  check(read_file_prefix(dirPath.string().c_str(), prefix, sizeof(prefix),
                         &size) == FileReadResult::Unreadable,
        "a directory's prefix reads Unreadable");
  check(read_file_prefix(okPath.string().c_str(), prefix, 0U, &size) ==
            FileReadResult::Unreadable,
        "a zero-capacity prefix is Unreadable");

  check_fingerprints(root);
  check_any_size(root);

  fs::remove_all(root, ec);
  return g_tests.finish("core file_read tests");
}

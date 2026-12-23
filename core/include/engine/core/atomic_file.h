// Declares the atomic file-commit helper authored-file saves route
// through so an interrupted or failed write can never destroy the
// previous valid file.

#pragma once

#include <cstddef>
#include <cstdio>

namespace engine::core {

/// Streams one atomic replacement in checked chunks, so large payloads
/// commit without being double-buffered in memory:
/// begin opens a uniquely named sibling temporary, write appends checked
/// chunks (any failure aborts and removes the temporary), commit
/// flushes, syncs, closes, and atomically renames over the destination.
/// A writer that may replace the destination only while it holds what it
/// expects calls prepare first and looks after it: the syncs are what
/// takes time, and only the rename is left then.
/// abort — also run by the destructor — discards the staged temporary
/// and leaves the destination untouched. One destination per writer at
/// a time; concurrent commits resolve as last-writer-wins.
class AtomicFileWriter final {
public:
  AtomicFileWriter() noexcept = default;
  ~AtomicFileWriter() noexcept;

  AtomicFileWriter(const AtomicFileWriter &) = delete;
  AtomicFileWriter &operator=(const AtomicFileWriter &) = delete;
  AtomicFileWriter(AtomicFileWriter &&) = delete;
  AtomicFileWriter &operator=(AtomicFileWriter &&) = delete;

  /// Opens the staged temporary beside destinationPath; false when a
  /// stage is already open or the paths do not fit.
  bool begin(const char *destinationPath) noexcept;
  /// Appends one checked chunk; a short write aborts the stage.
  bool write(const void *data, std::size_t sizeBytes) noexcept;
  /// Flush + sync + close, after which nothing can be appended and commit
  /// only renames. False when no stage is open, and, with the temporary
  /// removed, when a step fails.
  bool prepare() noexcept;
  /// prepare, unless that was done, + atomic rename, then a
  /// parent-directory sync where the rename alone does not put the entry
  /// on storage (POSIX; Windows renames write-through), so the new
  /// directory entry is durable and not just the bytes behind it. Each
  /// sync is the platform's strongest: on Apple F_FULLFSYNC, which empties
  /// the drive's write cache that fsync leaves full. False leaves the
  /// previous destination intact with the temporary removed. True once
  /// the rename has committed: a directory sync that fails afterwards, or
  /// a sync that had to fall back to a weaker primitive, is logged as an
  /// error rather than reported here, because the destination already
  /// holds the new payload and the caller must not treat its old file as
  /// intact.
  bool commit() noexcept;
  /// Discards the staged temporary without touching the destination.
  void abort() noexcept;

private:
  std::FILE *m_file = nullptr;
  /// Whether prepare has run, so only the rename is left, and whether its
  /// sync got only as far as a weaker primitive.
  bool m_prepared = false;
  bool m_syncDegraded = false;
  char m_tempPath[1024] = {};
  char m_destinationPath[1024] = {};
};

/// Writes the payload to a uniquely named sibling temporary file (flushed,
/// synced, and closed with every step checked), atomically renames it
/// over the destination, and — where the platform exposes a
/// directory-sync primitive, which Windows does not — syncs
/// the containing directory so the entry survives power loss; on any
/// failure before the rename the previous destination file is left
/// intact and the temporary is removed. Concurrent writers never share a
/// temporary; concurrent commits to the same destination resolve as
/// last-writer-wins.
bool atomic_write_file(const char *path, const void *data,
                       std::size_t size) noexcept;

/// Whether the file at `path` is named as an AtomicFileWriter names the
/// temporary of a file it has not put in place yet. One comes and goes with
/// every write, so it is no change to the folder it is in; one that a killed
/// process left is of no use to anybody.
bool is_staged_file(const char *path) noexcept;

/// Creates every missing segment of directoryPath and — where the
/// platform exposes a directory-sync primitive — syncs the parent that
/// now carries each newly created entry, so a file committed into the
/// directory afterwards is durable relative to a directory whose own
/// existence is durable too. Callers that write into a directory the
/// engine may have to create run this first; atomic_write_file
/// deliberately still refuses a destination whose directory is absent
/// rather than creating one behind the caller's back.
///
/// True when the directory is in place — whether it was already there or
/// this call created it. A durability degradation is logged rather than
/// reported here, because the directory does exist and the caller must
/// not treat the situation as "no directory". False only when a segment
/// could not be created, in which case the commit that would follow
/// cannot succeed and must not be attempted.
///
/// TODO(#358): Windows has no directory-sync primitive; entries created
/// there rest on whatever the filesystem provides.
bool create_directories_durably(const char *directoryPath) noexcept;

} // namespace engine::core

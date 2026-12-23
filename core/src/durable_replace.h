// Declares the durable-replacement protocol every authored-file commit
// runs: the staged payload is flushed, synced and closed,
// renamed over the destination, and the directory holding that entry is
// synced, so the rename itself survives power loss instead of only the
// bytes behind it. Its companion covers the step before — creating the
// directory the commit writes into, syncing the parent that now carries
// each newly created entry, so the file's durability rests on a
// directory whose own existence is durable too. The filesystem
// operations are injected rather than called directly so the fault
// branches — a directory that cannot be opened, a directory sync that
// fails after the rename already committed, a segment that cannot be
// created — are exercised on the same functions the production path
// runs.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace engine::core::detail {

/// Outcome of one replacement. The two middle values both mean the
/// destination now holds the new payload and the previous file is gone,
/// so neither may be reported to a caller as a failed save.
enum class ReplaceOutcome : std::uint8_t {
  /// Renamed, and the directory entry was synced: durable.
  Durable = 0,
  /// Renamed, but the replacement could not be proven durable: opening
  /// or syncing the containing directory failed, or the payload's sync
  /// only got as far as a weaker primitive (SyncResult::Degraded). The
  /// replacement stands; only its resistance to power loss is degraded,
  /// so the caller reports success and the protocol's user logs the
  /// degradation rather than swallowing it.
  ReplacedNotDurable,
  /// Renamed on a platform that exposes no directory-sync primitive, so
  /// the entry's durability is whatever the filesystem provides on its
  /// own. No supported platform reports this today; the branch stays
  /// because a table may still declare the primitive absent, and the
  /// protocol must keep saying so rather than claiming durability.
  ReplacedDurabilityUnavailable,
  /// The destination was never touched and the temporary was removed.
  Failed,
};

/// How far a sync got the bytes toward storage.
enum class SyncResult : std::uint8_t {
  /// The platform's strongest sync succeeded.
  Synced = 0,
  /// Only a weaker sync succeeded: the strongest one was refused (on
  /// Apple, F_FULLFSYNC on a filesystem that does not support it), so the
  /// bytes reached the drive but may still sit in its volatile cache. The
  /// replacement goes ahead and reports itself not proven durable.
  Degraded,
  /// No sync succeeded; the replacement must not go ahead.
  Failed,
};

/// The descriptor syncs sync_descriptor chooses between, injected so a
/// test can refuse either one. Each returns 0 on success and sets errno
/// otherwise, as the system calls do.
struct DescriptorSyncOps {
  /// The strongest sync the platform offers, or null when its plain sync
  /// is already the strongest: on Apple, fcntl(F_FULLFSYNC), which asks
  /// the drive to empty its write cache; plain fsync does not.
  int (*fullSync)(int descriptor) noexcept;
  /// fsync.
  int (*plainSync)(int descriptor) noexcept;
};

/// Syncs `descriptor` as far as the platform allows: the full sync when
/// there is one, falling back to the plain sync when the filesystem
/// refuses it (Degraded), and Failed when neither succeeds. Retries a
/// call interrupted by a signal (EINTR). POSIX only; allocates nothing.
SyncResult sync_descriptor(int descriptor,
                           const DescriptorSyncOps &ops) noexcept;

/// The production syncs: F_FULLFSYNC then fsync on Apple, fsync elsewhere.
const DescriptorSyncOps &production_descriptor_sync_ops() noexcept;

/// Directory handle held only between DirectoryOpen and DirectoryClose.
/// Wide enough for a pointer because the Windows primitive is a HANDLE;
/// the POSIX one is a file descriptor.
using DirectoryHandle = std::intptr_t;
/// Returned by open_parent_directory when the directory could not be
/// opened; the replacement stands but is not proven durable.
inline constexpr DirectoryHandle kInvalidDirectoryHandle = -1;
/// Returned by open_parent_directory when the platform exposes no
/// directory-sync primitive, so no open is attempted at all.
inline constexpr DirectoryHandle kDirectoryDurabilityUnavailable = -2;

/// Outcome of creating one directory segment.
enum class MakeDirectoryOutcome : std::uint8_t {
  /// The segment did not exist and now does, so its entry in the parent
  /// is new and that parent needs syncing.
  Created = 0,
  /// A directory was already there; nothing was added to the parent.
  AlreadyExists,
  /// The segment could not be created, or the name is taken by
  /// something that is not a directory.
  Failed,
};

/// Outcome of creating a whole directory path. Only Failed means the
/// destination directory is absent; the rest all leave it in place and
/// differ in how well its own entry is proven to survive power loss.
enum class CreateDirectoryOutcome : std::uint8_t {
  /// Every segment was created and each new entry's parent was synced.
  Durable = 0,
  /// Nothing needed creating, so nothing was synced: the path was
  /// already there, and whatever durability it had it keeps.
  AlreadyExists,
  /// Segments were created, but at least one parent could not be opened
  /// or synced. The directory stands; only its resistance to power loss
  /// is degraded, so the caller proceeds and logs the degradation.
  CreatedNotDurable,
  /// Segments were created on a platform that exposes no directory-sync
  /// primitive, so their entries' durability is whatever the filesystem
  /// provides on its own. No supported platform reports this today; the
  /// branch stays for a table that declares the primitive absent.
  CreatedDurabilityUnavailable,
  /// A segment could not be created, so the destination directory does
  /// not exist and no commit into it can succeed.
  Failed,
};

/// The filesystem operations the protocol issues. Production passes
/// production_replace_ops(); a test passes a table that records each
/// step and fails whichever one it is proving. Every member must be
/// non-null.
struct ReplaceOps {
  /// Creates one directory segment, distinguishing a directory it
  /// created — whose new entry the parent must sync — from one that was
  /// already there.
  MakeDirectoryOutcome (*make_directory)(const char *path) noexcept;
  /// Pushes buffered payload bytes to the operating system.
  bool (*flush_file)(std::FILE *file) noexcept;
  /// Forces the flushed payload to storage. Degraded lets the replacement
  /// go ahead but reports it ReplacedNotDurable.
  SyncResult (*sync_file)(std::FILE *file) noexcept;
  /// Closes the staged file; runs even after an earlier step failed.
  bool (*close_file)(std::FILE *file) noexcept;
  /// Atomically replaces the destination with the staged temporary.
  bool (*rename_file)(const char *from, const char *to) noexcept;
  /// Opens the directory containing filePath for syncing, or returns
  /// kInvalidDirectoryHandle / kDirectoryDurabilityUnavailable.
  DirectoryHandle (*open_parent_directory)(const char *filePath) noexcept;
  /// Forces the directory's entries to storage. False when that is not
  /// proven, including a sync that only got as far as a weaker primitive.
  bool (*sync_directory)(DirectoryHandle handle) noexcept;
  /// Releases a handle from open_parent_directory.
  void (*close_directory)(DirectoryHandle handle) noexcept;
  /// Discards the staged temporary after a failed or abandoned
  /// replacement.
  bool (*remove_file)(const char *path) noexcept;
  /// True when rename_file itself lands the new directory entry on
  /// storage, so the replacement is durable the moment it returns and
  /// the parent-directory sync that POSIX needs afterwards would prove
  /// nothing further. Windows sets it: MOVEFILE_WRITE_THROUGH does not
  /// return until the move is on the disk. It governs only the
  /// replacement — creating a directory has no equivalent flag, so that
  /// half syncs the parent on both platforms.
  bool rename_is_durable;
};

/// The operations the production commit path runs: mkdir (Windows:
/// _mkdir), buffered-file flush, sync_descriptor's syncs (Windows:
/// _commit), close, rename
/// (Windows: a replace-existing, write-through MoveFileEx), unlink
/// (Windows: DeleteFile), and an open plus sync of the containing
/// directory — O_RDONLY and sync_descriptor on POSIX, a writable
/// FILE_FLAG_BACKUP_SEMANTICS handle and FlushFileBuffers on Windows.
/// Each is the platform primitive over the caller's char buffer, so none
/// allocates: the table serves noexcept commit and abort paths whose
/// contract is to report failure, not to terminate.
const ReplaceOps &production_replace_ops() noexcept;

/// Creates every missing segment of directoryPath, syncing the parent
/// directory that carries each newly created entry before moving on, so
/// the whole path from an already-durable ancestor down to the
/// destination is durable before a file is committed into it. Existing
/// segments cost no sync. Creation stops at the first segment that
/// fails, leaving the segments already created in place.
///
/// A segment ending in ':' is a drive designator, not a directory, and
/// is stepped over rather than created; a leading or repeated separator
/// names no segment and is likewise skipped. A null, empty, or
/// over-long path reports Failed without touching the filesystem.
CreateDirectoryOutcome
durable_create_directories(const char *directoryPath,
                           const ReplaceOps &ops) noexcept;

/// The protocol's first half: flushes, syncs and closes an open staged
/// file, which leaves only durable_publish between it and the
/// destination. The file is closed in every outcome, and Failed removes
/// the temporary. A null argument reports Failed without touching the
/// filesystem.
SyncResult durable_prepare(std::FILE *file, const char *tempPath,
                           const ReplaceOps &ops) noexcept;

/// The second half: renames what durable_prepare left at `tempPath`, with
/// `prepared` its result, over the destination, then syncs the entry.
/// Failed removes the temporary and leaves the destination untouched.
ReplaceOutcome durable_publish(const char *tempPath,
                               const char *destinationPath, SyncResult prepared,
                               const ReplaceOps &ops) noexcept;

/// Runs the protocol over an open staged file, both halves in one. The
/// file is closed in every outcome, and a failure before the rename
/// removes the temporary and leaves the destination untouched. A null
/// argument reports Failed without touching the filesystem.
ReplaceOutcome durable_replace(std::FILE *file, const char *tempPath,
                               const char *destinationPath,
                               const ReplaceOps &ops) noexcept;

/// Copies the directory part of filePath into dst — "." when the path
/// names a bare file and "/" when it sits at the root. False (with dst
/// left empty) when the arguments are null or the result does not fit.
///
/// Resolves the Windows root shapes as well as POSIX ones, because both
/// branches of open_parent_directory call it. On Windows "C:/x" yields
/// "C:/" — the drive's root, not the bare "C:" that names the drive's
/// current directory — and "C:x" yields "C:", that drive's current
/// directory rather than the current drive's. A UNC "\\server\share\x"
/// yields "\\server\share": the share root does hold the entry, and
/// whether it can be opened and synced is the filesystem's answer to
/// give, reported as a degraded outcome rather than assumed.
bool parent_directory_of(char *dst, std::size_t dstCapacity,
                         const char *filePath) noexcept;

} // namespace engine::core::detail

// Declares vfs types and APIs for the Engine core engine.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/status.h"

namespace engine::core {

/// Initializes the owning system for vfs.
bool initialize_vfs() noexcept;
/// Shuts down the owning system for vfs.
void shutdown_vfs() noexcept;

// Mount a virtual prefix to an OS directory path.
// Example: mount("assets", "d:/dev/Engine/assets")
// Virtual path "assets/main.lua" resolves to "d:/dev/Engine/assets/main.lua".
bool mount(const char *virtualPrefix, const char *osDirectoryPath) noexcept;
/// Removes a mount; false when the prefix is unknown.
bool unmount(const char *virtualPrefix) noexcept;

/// Longest canonical virtual path, terminator included.
inline constexpr std::size_t kMaxVirtualPathLength = 512U;

/// Writes the canonical spelling of `virtualPath` into `out`:
///
/// - '\' is folded to '/';
/// - a run of separators collapses to one;
/// - a "." segment is dropped, so "assets/x", "./assets/x" and
///   "assets/./x" are one name;
/// - a trailing '/' is dropped;
/// - the "//" of a scheme such as "builtin://cube" is part of the name
///   and is kept, as is a single leading '/';
/// - case is preserved byte for byte, identically on every platform. Two
///   assets differing only by case are a portability conflict for the
///   project to diagnose, not something this function may fold away.
///
/// This is the spelling asset identity is derived from, so one asset owns
/// one id however a reference was written. It is deliberately *not* what
/// resolution accepts: the VFS keeps its stricter grammar, where a
/// remainder beginning with '/' is refused as absolute-looking. A path
/// this function accepts may therefore still fail to resolve; it will at
/// least carry the same id as its well-spelled form.
///
/// Refuses — clearing `out` and returning false:
///
/// - a null path, and one that is empty or holds nothing but separators,
///   "." segments or a bare scheme: none of those names an asset;
/// - a path whose canonical form does not fit `capacity` whole, since a
///   truncated identity names a different asset;
/// - any path with a ".." segment. It is refused rather than resolved: an
///   identity must not depend on the directory it was written from, and
///   resolving it here would let a caller spell a path that then passes
///   vfs_path_is_jailed.
bool canonical_virtual_path(const char *virtualPath, char *out,
                            std::size_t capacity) noexcept;

/// True when a script-supplied path stays inside the VFS jail: non-empty,
/// relative, forward slashes only, no drive designator, no ".." segment.
bool vfs_path_is_jailed(const char *virtualPath) noexcept;

/// True when the virtual path resolves to an existing file.
bool vfs_file_exists(const char *virtualPath) noexcept;

/// True when the virtual path (a mount prefix alone included) resolves to
/// an existing directory.
bool vfs_directory_exists(const char *virtualPath) noexcept;
/// True when the OS path (not a virtual one) names an existing directory;
/// false for null or empty. No allocation.
bool os_directory_exists(const char *osPath) noexcept;
/// True when the OS path (not a virtual one) names an existing file that
/// is not a directory; false for null or empty. No allocation.
bool os_file_exists(const char *osPath) noexcept;
/// True when another program still has the file at the OS path open to write
/// it, or lets nobody else read it, as one that copies the file there does
/// until it has it whole. Only Windows can tell: false on every other
/// system, and for a path that is no file. No allocation.
bool os_file_is_being_written(const char *osPath) noexcept;

/// Size in bytes of the regular file the virtual path resolves to; false
/// when the path does not resolve or names something other than a regular
/// file. Answers from file metadata without opening the file, so a caller
/// can refuse an oversized input before any of it is read.
bool vfs_file_size(const char *virtualPath, std::uint64_t *outSize) noexcept;

/// Reads the whole file into a heap-allocated buffer. Caller must call
/// vfs_free() on success. Same categories as vfs_read_binary_bounded.
Status vfs_read_binary(const char *virtualPath, void **outData,
                       std::size_t *outSize) noexcept;

/// Reads the whole file into a heap-allocated buffer only when it holds
/// at most maxBytes. The size is taken from the open handle the read then
/// consumes, so the bound applies to the bytes actually allocated and
/// read, not to metadata that could change before the read opens the
/// file. Categories: InvalidArgument for a null out pointer; NotFound when
/// the path does not resolve or the file cannot be opened;
/// CapacityExhausted when the file exceeds maxBytes, with *outSize
/// carrying the measured size and *outData null; IoFailed when the size
/// query, the allocation or the read fails. Caller must call vfs_free()
/// on success.
Status vfs_read_binary_bounded(const char *virtualPath, std::uint64_t maxBytes,
                               void **outData, std::size_t *outSize) noexcept;

/// Reads the whole text file into a null-terminated heap buffer. Caller
/// must call vfs_free() on success. Same categories as
/// vfs_read_binary_bounded.
Status vfs_read_text(const char *virtualPath, char **outText,
                     std::size_t *outSize) noexcept;

/// Atomically replaces the resolved path via a staged sibling write;
/// false on any IO failure (incl. close-flush), previous file kept.
bool vfs_write_binary(const char *virtualPath,
                      const void *data,
                      std::size_t size) noexcept;

/// Atomically replaces the resolved path with text; same contract as
/// vfs_write_binary.
bool vfs_write_text(const char *virtualPath,
                    const char *text,
                    std::size_t size) noexcept;

// Free a buffer returned by vfs_read_binary or vfs_read_text.
void vfs_free(void *buffer) noexcept;

// Return the file's modification time in nanoseconds since the Unix epoch
// on every platform, or 0 on failure. Full platform precision (nanoseconds
// on POSIX, 100 ns on Windows), so two writes inside one second compare
// unequal; values are for change detection, not for display. The
// representable range is what a signed 64-bit nanosecond count holds,
// about 292 years either side of 1970 (1677-09-21 to 2262-04-11); a file
// stamped outside it (an archive-preserved or skewed timestamp) reads as
// the nearer bound, INT64_MIN or INT64_MAX, never a wrapped value, so it
// still compares as present, keeps its ordering against in-range stamps,
// and two stamps beyond the same bound compare equal.
std::int64_t vfs_file_mtime(const char *virtualPath) noexcept;

// The same modification time for an OS path that never went through a
// mount (the script watcher's cwd-relative chunks); vfs_file_mtime is this
// after resolution, so every watcher in the tree shares one reading.
std::int64_t file_mtime_ns(const char *osPath) noexcept;

// The range conversions behind file_mtime_ns, exposed so their saturation
// boundaries are testable exactly on every platform: a POSIX
// seconds + nanoseconds pair, and a Windows FILETIME tick count (100 ns
// intervals since 1601-01-01). Both saturate to INT64_MIN / INT64_MAX
// instead of overflowing; the nanosecond field may carry any value and
// is folded in with the same saturation.
std::int64_t file_time_ns_from_unix(std::int64_t seconds,
                                    std::int64_t nanoseconds) noexcept;
std::int64_t file_time_ns_from_filetime(std::uint64_t ticks) noexcept;

// Resolve a virtual path to the underlying OS path. Returns false if the
// virtual prefix is not mounted or the buffer is too small.
bool vfs_resolve_os_path(const char *virtualPath,
                         char *outBuffer,
                         std::size_t bufferCapacity) noexcept;

} // namespace engine::core

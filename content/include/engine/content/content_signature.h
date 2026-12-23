// Declares the signatures of content: one number for a file, for the files of
// a folder, or for everything below one, which the editor compares to learn
// that files changed while its author was in another program, without opening
// any of them.

#pragma once

#include <cstdint>
#include <optional>

namespace engine::content {

struct WalkedPath;

/// A number for every file and folder below `osRoot` by its path, and a
/// file's by its size and the time it was last written too. It is the same
/// number while none of that changes, in whatever order the file system
/// lists them. A sidecar counts as any file does; what
/// is_hidden_content_path hides does not, nor what is in a folder that cannot
/// be read. Nothing when `osRoot` itself cannot be read to its end. It opens
/// no file, but it walks the whole folder: for an author's action, never a
/// frame.
std::optional<std::uint64_t> content_signature(const char *osRoot) noexcept;

/// What the file at `relative`, its path from `osRoot` spelled with '/', adds
/// to content_signature(osRoot): whoever wrote it knows the folder's signature
/// after that without another walk.
std::uint64_t content_signature_part(const char *osRoot,
                                     const char *relative) noexcept;

/// What the file or folder that a walk of a root is at adds to
/// content_signature of it.
std::uint64_t content_signature_part(const WalkedPath &path) noexcept;

/// The number of the file at `osPath` alone, by its name, its size and the
/// time it was last written. A path where no file is has one too, the same
/// each time.
std::uint64_t file_signature(const char *osPath) noexcept;

/// One number for the files in `osFolder` itself whose names `counts`
/// accepts: the same while none of them is added, removed or written. Zero
/// when there are none, or no such folder.
std::uint64_t
folder_files_signature(const char *osFolder,
                       bool (*counts)(const char *filename)) noexcept;

} // namespace engine::content

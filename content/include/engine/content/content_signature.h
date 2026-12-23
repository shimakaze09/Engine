// Declares the signatures of content: one number for a file, for the files of
// a folder, for everything below one, or for what a cook read and made, which
// the editor compares to learn that files changed while its author was in
// another program, without opening any of them but a cook's stamp.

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

/// The numbers of the files one cook is known to have to do with.
struct CookedFiles final {
  /// The files it read beside the source: the same while none of them is
  /// written, removed or, where one was missing, added.
  std::uint64_t read = 0U;
  /// What it left: its stamp, a journal, its outputs, and the assets of
  /// their own that hold the path of one, with their sidecars.
  std::uint64_t made = 0U;
};

/// The numbers of the last cook that wrote `osOutput`, a primary output, going
/// by its stamp; both 0 for an empty path. Without a stamp there are none it
/// read. They do not depend on how the path of the folder is spelled. Reads
/// the stamp and allocates: cold path.
CookedFiles cooked_files_signature(const char *osOutput);

} // namespace engine::content

// Declares how the imports the editor starts by itself (editor_asset_imports.h)
// tell that a source may no longer be as it was imported, without opening a
// file but a cook's stamp: one number for the files that its import reads and
// one for those it made, by the name, size and time of each
// (content_signature.h), and the record of them that is kept between sessions.
// That a number changed does not say that the source has to be imported again,
// which the asset packer knows, going by what is in the files; it says when to
// ask it.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "editor_asset_packer.h"

namespace engine::editor {

struct AssetIndexEntry;

/// The files of one source's import, as they are at one moment.
struct ImportFiles final {
  /// What the import reads: the source and, for a cook, its import settings
  /// with those of every folder it is in, all that its last cook read, there or
  /// not, and the packer.
  std::uint64_t read = 0U;
  /// What the last import made.
  std::uint64_t made = 0U;

  friend bool operator==(const ImportFiles &, const ImportFiles &) = default;
};

/// The OS path of the primary output that the last cook of `source` wrote, by
/// whose stamp the others are known; "" for a texture, whose import is a
/// picture, and for a source that was not cooked.
std::string imported_output(const AssetIndexEntry &source);

/// ImportFiles::made of the source at OS path `osPath`, whose last cook wrote
/// `output`, now. Reads the disk.
std::uint64_t made_by_import(const char *osPath, const std::string &output);

/// Reads the files of the sources the asset index lists, those of one folder's
/// sources that are the same only once: for one pass over the index, not to be
/// kept.
class ImportFilesReader final {
public:
  /// Finds the packer.
  ImportFilesReader() noexcept;

  /// Whether what imports `source` is there: the packer, and the shader
  /// compiler for a surface.
  bool can_import(const AssetIndexEntry &source) const noexcept;
  /// The files of `source`, whose last cook wrote `output`, now.
  ImportFiles files_of(const AssetIndexEntry &source,
                       const std::string &output);
  /// One number for the files in the folder of `source` that a cook of it could
  /// read, though the last one may not have, as a .bin that was missing then.
  std::uint64_t files_beside(const AssetIndexEntry &source);

private:
  PackerTools tools_{};
  std::uint64_t packer_ = 0U;
  /// By folder.
  std::map<std::string, std::uint64_t> settings_{};
  std::map<std::string, std::uint64_t> beside_{};
};

/// By project path, the ImportFiles of each source when it was last known to be
/// as it was imported, as one number (import_state).
using ImportRecord = std::map<std::string, std::uint64_t, std::less<>>;

/// The number that stands for `files` in an ImportRecord.
std::uint64_t import_state(const ImportFiles &files) noexcept;

/// The record that the open project has in its per-user folder; empty when
/// there is none, and when it does not read, with a Warning in the log: the
/// packer is then asked about every source once.
ImportRecord read_import_record();
/// Keeps `record` there for the next session. The one there stays, with a
/// Warning, when it cannot be written.
void write_import_record(const ImportRecord &record);

} // namespace engine::editor

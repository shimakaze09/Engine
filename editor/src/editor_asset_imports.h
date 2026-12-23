// Declares the imports the editor starts by itself, as Unity and Godot do for
// what appears or changes in a project's folder: the first cook of each model
// and surface never cooked, and the picture of each texture whose tile has
// none; one more cook of each that was renamed outside the editor together with
// all it was cooked to, so that its stamp lists the names those files have; and
// another run of the packer for each source that may no longer be as it was
// imported, since the files that its import read or made are not
// (editor_import_state.h). The packer goes by what is in the files, so of those
// it cooks the ones that changed. One that was cooked is asked about once more
// as soon as the folder was listed again: only the stamp of its cook says what
// that read, and any of it may have changed meanwhile.
// What there is to do is read from the asset index whenever that was made anew,
// so a file copied in, one that was edited or moved and a project cloned
// without its cooked files are all taken up the same way. The imports go to the
// reimport queue (editor_reimport.h) one at a time, what was never imported
// first, and only while it has nothing else to do, so what an author asks for
// waits for one of them at most. What is as it was imported is remembered
// between sessions, so opening a project asks only about what changed since. A
// source whose import failed is tried again once it, its settings, those of a
// folder it is in, what its last cook read or made, or a file beside it that
// its cook could read has changed, once the source that kept it from cooking
// (cook_output_path) no longer does, or once an author asks for a refresh, not
// before.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "editor_import_state.h"
#include "editor_reimport.h"

namespace engine::editor {

/// How the imports stand. The text lasts until the next call on them.
struct AssetImportStatus final {
  /// Sources still to import or to check, the one running included.
  std::size_t left = 0U;
  /// Imports that made something since the project was opened.
  std::size_t imported = 0U;
  /// Sources whose last import failed.
  std::size_t failed = 0U;
  /// The project path of the one running; "" when none is.
  const char *running = "";
  /// Whether all that are left were imported before, so only those that changed
  /// are imported again.
  bool updating = false;
  /// Whether that has only just begun, and may be over before anybody could
  /// read of it.
  bool brief = false;
  /// Nothing is imported, because there is no asset packer to run.
  bool noPacker = false;
};

/// What became of the running import.
enum class ImportOutcome : std::uint8_t {
  /// None was running, or it still is.
  None,
  /// It ended and made nothing the asset index does not list.
  Ended,
  /// It ended and made files the asset index does not list yet.
  MadeFiles,
};

/// The imports of the open project. Main thread only.
class AssetImports final {
public:
  /// Takes in how the running import went, once `queue` has finished it.
  ImportOutcome finish(const ReimportQueue &queue) noexcept;
  /// Reads what there is to import, when the asset index was made anew since
  /// the last call, and with `mayStart` gives `queue` the next source when it
  /// is idle. Once none is left, logs one line for the models and surfaces
  /// imported and writes down for the next session which sources are as they
  /// were imported. `nowNs` is a monotonic clock, for AssetImportStatus::brief.
  /// Reads the disk only when the index changed or an import starts.
  void update(ReimportQueue &queue, bool mayStart,
              std::uint64_t nowNs = 0U) noexcept;
  /// Forgets what failed, so the next list has it again, and looks for the
  /// packer again after an update found none.
  void retry() noexcept;
  /// Whether none is running and none will be by itself: nothing is left, or
  /// there is no packer.
  bool idle() const noexcept;
  /// Whether none is running and all there was to import is done, or cannot be:
  /// what is left, if anything, was cooked a moment ago and is only asked about
  /// once more, which rarely makes a file.
  bool imported_all() const noexcept;
  AssetImportStatus status() const noexcept;
  /// The project paths of the sources whose last import failed, sorted.
  std::vector<std::string> failed_sources() const;
  /// Why the last import of the source at project path `source` failed;
  /// nullptr when it did not, and when there was none. Lasts until the next
  /// call that changes the imports.
  const char *failure(const char *source) const noexcept;
  /// Whether the import that failed was of a source imported before, so what
  /// that import made is still in use.
  bool failed_again(const char *source) const noexcept;
  /// Whether the source at project path `source` is being imported or is
  /// still to be.
  bool pending(const char *source) const noexcept;
  /// Forgets everything, for the next project, once what the next session of
  /// this one goes by is written.
  void reset() noexcept;

private:
  /// The source that is being imported.
  struct Running final {
    /// Its job in the queue; 0 when there is none.
    std::uint32_t job = 0U;
    std::string source{};
    std::string osPath{};
    /// Whether it was never imported before.
    bool isNew = false;
    /// The primary output its last cook wrote, and its files when the run
    /// started.
    std::string output{};
    ImportFiles files{};
    std::uint64_t beside = 0U;
  };
  /// An import that failed.
  struct Failure final {
    std::string why{};
    /// The files of its source after it (import_state), and those beside
    /// (ImportFilesReader::files_beside) before.
    std::uint64_t state = 0U;
    std::uint64_t beside = 0U;
    /// Whether another source kept it from cooking (cook_output_path).
    bool barred = false;
    /// Whether the source had been imported before.
    bool again = false;
  };

  void list() noexcept;
  /// Whether the source `entry` with the files `files` is as it was imported,
  /// or its import failed and nothing changed since.
  bool is_settled(const AssetIndexEntry &entry, const ImportFiles &files,
                  ImportFilesReader &reader) const;
  void start_next(ReimportQueue &queue) noexcept;
  void start(ReimportQueue &queue, const AssetIndexEntry &entry);
  /// Takes in that the running source's import failed.
  void fail(const char *why, bool barred);
  void log_batch() noexcept;
  void save_record();

  /// The asset index's entries still to import, in order; those before next_
  /// were started, those from firstKnown_ on were imported before, and those
  /// from firstCheck_ on were cooked and not asked about since.
  std::vector<std::size_t> waiting_{};
  std::size_t next_ = 0U;
  std::size_t firstKnown_ = 0U;
  std::size_t firstCheck_ = 0U;
  /// The asset_index_walk that waiting_ was read from.
  std::uint64_t walk_ = 0U;
  Running running_{};
  /// By project path, for as long as they are listed and do not wait: the
  /// sources that are as they were imported, and the imports that failed.
  ImportRecord imported_{};
  std::map<std::string, Failure, std::less<>> failures_{};
  /// The sources that were cooked and not asked about since.
  std::set<std::string, std::less<>> cooked_{};
  /// What the project's record holds, once it was read.
  std::optional<ImportRecord> recorded_{};
  std::size_t importedCount_ = 0U;
  /// Cooks that worked since the last line about them, and the last one.
  std::size_t batchCount_ = 0U;
  std::string batchLast_{};
  bool noPacker_ = false;
  /// The clock at the last update, and when all that was left had been
  /// imported before; 0 while that is not so.
  std::uint64_t nowNs_ = 0U;
  std::uint64_t updatingSinceNs_ = 0U;
};

} // namespace engine::editor

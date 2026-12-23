// Declares the imports the editor starts by itself, as Unity and Godot do for
// what appears in a project's folder: the first cook of each model and
// surface never cooked; one more of each that was renamed outside the editor
// together with all it was cooked to, so that its stamp lists the names those
// files have; and the picture of each texture whose tile has none.
// What is missing is read from the asset index whenever that changed, so a
// file copied in, one that moved and a project cloned without its cooked
// files are all taken up the same way. The imports go to the reimport queue
// (editor_reimport.h) one at a time, in the order the index lists their
// sources, those of pictures last, and only while it has nothing else to do,
// so what an author asks for waits for one of them at most. A source whose
// import failed is tried again once it, its settings, those of a folder it is
// in or a file beside it that its cook could read has changed, once the source
// that kept it from cooking (cook_output_path) no longer does, or once an
// author asks for a refresh, not before.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace engine::editor {

class ReimportQueue;

/// How the imports stand. The text lasts until the next call on them.
struct AssetImportStatus final {
  /// Sources still to import, the one running included.
  std::size_t left = 0U;
  /// Sources imported since the project was opened.
  std::size_t imported = 0U;
  /// Sources without an import because their last one failed.
  std::size_t failed = 0U;
  /// The project path of the one running; "" when none is.
  const char *running = "";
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
  /// Reads what is missing, when the asset index changed since the last call,
  /// and with `mayStart` gives `queue` the next source when it is idle. Logs
  /// one line for the models and surfaces imported once none is left. Reads
  /// the disk only when the index changed or an import starts.
  void update(ReimportQueue &queue, bool mayStart) noexcept;
  /// Forgets what failed, so the next list has it again, and looks for the
  /// packer again after an update found none.
  void retry() noexcept;
  /// Whether none is running and none will be by itself: nothing is left, or
  /// there is no packer.
  bool idle() const noexcept;
  AssetImportStatus status() const noexcept;
  /// The project paths of the sources whose last import failed, sorted.
  std::vector<std::string> failed_sources() const;
  /// Why the last import of the source at project path `source` failed;
  /// nullptr when it did not, and when there was none. Lasts until the next
  /// call that changes the imports.
  const char *failure(const char *source) const noexcept;
  /// Whether the source at project path `source` is being imported or is
  /// still to be.
  bool pending(const char *source) const noexcept;
  /// Forgets everything, for the next project.
  void reset() noexcept;

private:
  /// The last import of one source.
  struct Attempt final {
    /// What the files it could read were then (import_state).
    std::uint64_t files = 0U;
    /// Why it failed; "" when it did not.
    std::string failure{};
    /// Whether that was another source's doing (cook_output_path).
    bool barred = false;
  };

  void list() noexcept;
  void start_next(ReimportQueue &queue) noexcept;
  void log_batch() noexcept;

  /// The entries of the asset index to import, in order, as it was at
  /// generation_; those before next_ were started.
  std::vector<std::size_t> waiting_{};
  std::size_t next_ = 0U;
  std::uint64_t generation_ = 0U;
  /// By project path, for the sources still without an import.
  std::map<std::string, Attempt, std::less<>> attempts_{};
  /// The running import's job and source; 0 and "" when there is none.
  std::uint32_t job_ = 0U;
  std::string running_{};
  std::size_t imported_ = 0U;
  /// Cooks that worked since the last line about them, and the last one.
  std::size_t batchCount_ = 0U;
  std::string batchLast_{};
  bool noPacker_ = false;
};

} // namespace engine::editor

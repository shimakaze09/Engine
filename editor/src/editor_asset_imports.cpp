// Implements the imports the editor starts by itself, declared in
// editor_asset_imports.h, over the asset index and the reimport queue.

#include "editor_asset_imports.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <expected>
#include <optional>
#include <utility>

#include "editor_asset_index.h"
#include "editor_asset_packer.h"
#include "editor_cook_output.h"
#include "engine/content/cook_stamp_names.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.import";
/// How long the runs for what was imported before go on before they are worth
/// telling of: most find nothing to do, and are over at once.
constexpr std::uint64_t kBriefNs = 500000000ULL;

/// What importing a source is.
struct SourceImport final {
  ReimportPurpose purpose = ReimportPurpose::Import;
  /// Whether it was never imported.
  bool isNew = false;
  /// imported_output.
  std::string output{};
};

/// Whether `entry` was cooked, as far as its files tell, under the name that
/// `output`, the primary output of its last cook, has.
bool is_cooked(const AssetIndexEntry &entry, const std::string &output) {
  if (!cook_compiles_shaders(entry.osPath)) {
    return (entry.partCount != 0U) && !entry.cookRenamed;
  }
  // A surface's cook writes its index last, for any surface of that name.
  return core::os_file_exists(output.c_str()) &&
         !cooked_from_another(output.c_str(), entry.guid) &&
         !content::read_stamped_names(output).renamed();
}

/// What importing `entry` is. Nothing for what the editor does not import:
/// anything but a model, a surface and a texture it can make a picture of, one
/// without an identity, which the packer does not cook, or without a path in
/// the project, and a surface whose path leaves its cook no room.
std::optional<SourceImport> import_of(const AssetIndexEntry &entry) {
  if (!entry.hasSidecar || (entry.virtualPath[0] == '\0')) {
    return std::nullopt;
  }
  if (can_picture(entry.osPath)) {
    return SourceImport{ReimportPurpose::Picture, entry.pictureState == 0U, {}};
  }
  if (!is_reimportable(entry.osPath)) {
    return std::nullopt;
  }
  std::string output = imported_output(entry);
  if (output.empty() && cook_compiles_shaders(entry.osPath)) {
    return std::nullopt;
  }
  const bool isNew = !is_cooked(entry, output);
  return SourceImport{isNew ? ReimportPurpose::Import : ReimportPurpose::Update,
                      isNew, std::move(output)};
}

/// The place of a source among those still to import. One never imported comes
/// first, since it cannot be used before; of either kind a texture comes last,
/// as it can be used without its picture; and what was cooked a moment ago
/// waits until all else is.
std::size_t rank_of(const SourceImport &import, bool cooked) noexcept {
  if (cooked) {
    return 4U;
  }
  return (import.isNew ? 0U : 2U) +
         ((import.purpose == ReimportPurpose::Picture) ? 1U : 0U);
}

/// Whether another source keeps the one at `sourcePath` from cooking.
bool is_barred(const char *sourcePath) noexcept {
  char output[kReimportPathBytes] = {};
  char why[kReimportMessageBytes] = {};
  return !cook_output_path(sourcePath, output, sizeof(output), why,
                           sizeof(why));
}

/// Moves what `from` has for `source`, if anything, to `to`.
template <typename Sources>
void keep(Sources &from, const char *source, Sources &to) {
  const auto at = from.find(source);
  if (at != from.end()) {
    to.insert(from.extract(at));
  }
}

} // namespace

ImportOutcome AssetImports::finish(const ReimportQueue &queue) noexcept {
  const ReimportJob *job = queue.find(running_.job);
  if ((running_.job == 0U) ||
      ((job != nullptr) && ((job->state == ReimportState::Queued) ||
                            (job->state == ReimportState::Running)))) {
    return ImportOutcome::None;
  }
  if ((job == nullptr) || (job->state == ReimportState::Failed)) {
    fail((job != nullptr) ? job->message : "it did not finish",
         (job != nullptr) && (job->purpose != ReimportPurpose::Picture) &&
             is_barred(job->source));
    return ImportOutcome::Ended;
  }
  const Running run = std::exchange(running_, Running{});
  // One is asked about after its cook, but not after a second in a row: what
  // the packer never finds as it left it would be cooked for ever.
  const bool checked = cooked_.erase(run.source) != 0U;
  const bool picture = job->purpose == ReimportPurpose::Picture;
  importedCount_ += (job->madeFiles && !checked) ? 1U : 0U;
  if (job->madeFiles && !checked && !picture) {
    cooked_.insert(run.source);
    ++batchCount_;
    batchLast_ = run.source;
    return ImportOutcome::MadeFiles;
  }
  imported_[run.source] = import_state(ImportFiles{
      run.files.read, made_by_import(run.osPath.c_str(), run.output)});
  if (picture) {
    static_cast<void>(renew_asset_index_picture(run.osPath.c_str()));
    return ImportOutcome::Ended;
  }
  return job->madeFiles ? ImportOutcome::MadeFiles : ImportOutcome::Ended;
}

void AssetImports::fail(const char *why, bool barred) {
  const Running run = std::exchange(running_, Running{});
  const bool cooked = cooked_.erase(run.source) != 0U;
  failures_[run.source] = Failure{
      why,
      import_state(ImportFiles{run.files.read,
                               made_by_import(run.osPath.c_str(), run.output)}),
      run.beside, barred, !run.isNew || cooked};
}

void AssetImports::update(ReimportQueue &queue, bool mayStart,
                          std::uint64_t nowNs) noexcept {
  if (asset_index_built() && (walk_ != asset_index_walk())) {
    list();
  }
  if (mayStart && !noPacker_ && (running_.job == 0U) && queue.idle()) {
    start_next(queue);
  }
  nowNs_ = nowNs;
  if (!status().updating) {
    updatingSinceNs_ = 0U;
  } else if (updatingSinceNs_ == 0U) {
    updatingSinceNs_ = nowNs;
  }
}

void AssetImports::retry() noexcept {
  noPacker_ = false;
  failures_.clear();
}

bool AssetImports::is_settled(const AssetIndexEntry &entry,
                              const ImportFiles &files,
                              ImportFilesReader &reader) const {
  const std::uint64_t state = import_state(files);
  const auto imported = imported_.find(entry.virtualPath);
  if (imported != imported_.end()) {
    return imported->second == state;
  }
  const auto failed = failures_.find(entry.virtualPath);
  return (failed != failures_.end()) && (failed->second.state == state) &&
         (failed->second.beside == reader.files_beside(entry)) &&
         (!failed->second.barred || is_barred(entry.osPath));
}

void AssetImports::list() noexcept {
  walk_ = asset_index_walk();
  if (!recorded_.has_value()) {
    recorded_ = read_import_record();
    imported_ = *recorded_;
  }
  ImportRecord imported{};
  std::map<std::string, Failure, std::less<>> failures{};
  std::set<std::string, std::less<>> cooked{};
  std::array<std::vector<std::size_t>, 5U> ranks{};
  ImportFilesReader reader{};
  for (std::size_t i = 0U; i < asset_index_count(); ++i) {
    const AssetIndexEntry &entry = *asset_index_entry(i);
    const std::optional<SourceImport> import = import_of(entry);
    if (!import.has_value()) {
      continue;
    }
    keep(cooked_, entry.virtualPath, cooked);
    if (running_.source == entry.virtualPath) {
      continue;
    }
    // Nothing could tell whether one that was imported changed, without what
    // imports it.
    if ((!import->isNew && !reader.can_import(entry)) ||
        is_settled(entry, reader.files_of(entry, import->output), reader)) {
      keep(imported_, entry.virtualPath, imported);
      keep(failures_, entry.virtualPath, failures);
      continue;
    }
    ranks[rank_of(*import, cooked.contains(entry.virtualPath))].push_back(i);
  }
  imported_ = std::move(imported);
  failures_ = std::move(failures);
  cooked_ = std::move(cooked);
  next_ = 0U;
  firstKnown_ = ranks[0].size() + ranks[1].size();
  firstCheck_ = firstKnown_ + ranks[2].size() + ranks[3].size();
  waiting_.clear();
  for (const std::vector<std::size_t> &rank : ranks) {
    waiting_.insert(waiting_.end(), rank.begin(), rank.end());
  }
}

void AssetImports::start_next(ReimportQueue &queue) noexcept {
  while (next_ < waiting_.size()) {
    start(queue, *asset_index_entry(waiting_[next_]));
    if (noPacker_) {
      return;
    }
    ++next_;
    if (running_.job != 0U) {
      return;
    }
  }
  log_batch();
  save_record();
}

void AssetImports::start(ReimportQueue &queue, const AssetIndexEntry &entry) {
  std::optional<SourceImport> import = import_of(entry);
  if (!import.has_value()) {
    return;
  }
  ImportFilesReader reader{};
  Running run{0U,
              entry.virtualPath,
              entry.osPath,
              import->isNew,
              std::move(import->output),
              {},
              reader.files_beside(entry)};
  run.files = reader.files_of(entry, run.output);
  const std::expected<std::uint32_t, ReimportRefusal> id =
      queue.request(entry.osPath, import->purpose);
  if (!id.has_value()) {
    core::log_path_diagnostic(core::LogLevel::Warning, kLogChannel,
                              entry.virtualPath,
                              reimport_refusal_text(id.error()));
    if (id.error() == ReimportRefusal::NoPacker) {
      noPacker_ = true;
      return;
    }
  }
  running_ = std::move(run);
  if (!id.has_value()) {
    fail(reimport_refusal_text(id.error()), false);
    return;
  }
  running_.job = *id;
}

void AssetImports::log_batch() noexcept {
  const std::size_t count = std::exchange(batchCount_, 0U);
  if (count == 0U) {
    return;
  }
  char line[kReimportPathBytes + 64U] = {};
  if (count == 1U) {
    std::snprintf(line, sizeof(line), "imported %s", batchLast_.c_str());
  } else {
    std::snprintf(line, sizeof(line), "imported %zu models and surfaces",
                  count);
  }
  core::log_message(core::LogLevel::Info, kLogChannel, line);
}

void AssetImports::save_record() {
  if (recorded_.has_value() && (*recorded_ != imported_)) {
    recorded_ = imported_;
    write_import_record(imported_);
  }
}

bool AssetImports::idle() const noexcept {
  return (running_.job == 0U) && (noPacker_ || (next_ >= waiting_.size()));
}

bool AssetImports::imported_all() const noexcept {
  return (running_.job == 0U) && (noPacker_ || (next_ >= firstCheck_));
}

AssetImportStatus AssetImports::status() const noexcept {
  AssetImportStatus status{};
  status.left = (waiting_.size() - next_) + ((running_.job != 0U) ? 1U : 0U);
  status.imported = importedCount_;
  status.failed = failures_.size();
  status.running = running_.source.c_str();
  status.updating =
      (status.left != 0U) && (next_ >= firstKnown_) && !running_.isNew;
  status.brief = status.updating && ((nowNs_ - updatingSinceNs_) < kBriefNs);
  status.noPacker = noPacker_;
  return status;
}

std::vector<std::string> AssetImports::failed_sources() const {
  std::vector<std::string> failed{};
  failed.reserve(failures_.size());
  for (const auto &[source, failure] : failures_) {
    failed.push_back(source);
  }
  return failed;
}

const char *AssetImports::failure(const char *source) const noexcept {
  const auto failed = failures_.find(source);
  return (failed != failures_.end()) ? failed->second.why.c_str() : nullptr;
}

bool AssetImports::failed_again(const char *source) const noexcept {
  const auto failed = failures_.find(source);
  return (failed != failures_.end()) && failed->second.again;
}

bool AssetImports::pending(const char *source) const noexcept {
  if ((running_.job != 0U) && (running_.source == source)) {
    return true;
  }
  if (walk_ != asset_index_walk()) {
    return false;
  }
  for (std::size_t i = next_; i < waiting_.size(); ++i) {
    if (std::strcmp(asset_index_entry(waiting_[i])->virtualPath, source) == 0) {
      return true;
    }
  }
  return false;
}

void AssetImports::reset() noexcept {
  save_record();
  *this = AssetImports{};
}

} // namespace engine::editor

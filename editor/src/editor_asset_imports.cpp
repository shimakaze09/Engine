// Implements the imports the editor starts by itself, declared in
// editor_asset_imports.h, over the asset index and the reimport queue.

#include "editor_asset_imports.h"

#include <cstdio>
#include <cstring>
#include <expected>
#include <optional>
#include <utility>

#include "editor_asset_index.h"
#include "editor_asset_packer.h"
#include "editor_cook_output.h"
#include "editor_reimport.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/content_signature.h"
#include "engine/content/cook_stamp_names.h"
#include "engine/content/import_settings_resolve.h"
#include "engine/core/atomic_file.h"
#include "engine/core/hash.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/shader_system.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.import";

/// folder_files_signature of each folder asked for, by its path: a pack's
/// sources share a few.
using FolderStates = std::map<std::string, std::uint64_t>;

/// Whether the cook of a source could read the file called `filename` beside
/// it: another source, a texture, or a file of no type the engine knows, as a
/// glTF's .bin is. What a cook makes is none of these, nor is what one that is
/// running has yet to put in place.
bool cook_could_read(const char *filename) noexcept {
  if (is_hidden_from_index(filename) || core::is_staged_file(filename)) {
    return false;
  }
  const content::AssetClassification type =
      content::classify_asset_path(filename);
  return (type.tag == content::AssetTypeTag::Unknown) ||
         (type.tag == content::AssetTypeTag::Texture) ||
         is_reimportable(filename);
}

/// What `entry` could have and has not: the cook of a model or a surface under
/// the name it was cooked to, or the picture of a texture. Nothing for any
/// other, and for a source without an identity, which the packer does not
/// cook.
std::optional<ReimportPurpose>
missing_import(const AssetIndexEntry &entry) noexcept {
  if (!entry.hasSidecar) {
    return std::nullopt;
  }
  if (entry.kind == content::AssetTypeTag::Texture) {
    return (!entry.hasThumbnail && can_picture(entry.osPath))
               ? std::optional(ReimportPurpose::Picture)
               : std::nullopt;
  }
  if (!is_reimportable(entry.osPath)) {
    return std::nullopt;
  }
  if (!cook_compiles_shaders(entry.osPath)) {
    return ((entry.partCount == 0U) || entry.cookRenamed)
               ? std::optional(ReimportPurpose::Import)
               : std::nullopt;
  }
  // A surface's cook writes its index last, for any surface of that name.
  char index[kMaxAssetIndexPath + 32U] = {};
  const bool cooked =
      !renderer::cooked_surface_index_path(entry.osPath, index,
                                           sizeof(index)) ||
      (core::os_file_exists(index) && !cooked_from_another(index, entry.guid) &&
       !content::read_stamped_names(index).renamed());
  return cooked ? std::nullopt : std::optional(ReimportPurpose::Import);
}

/// Whether another source keeps the one at `sourcePath` from cooking.
bool is_barred(const char *sourcePath) noexcept {
  char output[kReimportPathBytes] = {};
  char why[kReimportMessageBytes] = {};
  return !cook_output_path(sourcePath, output, sizeof(output), why,
                           sizeof(why));
}

/// One number for what an import of `entry` reads: its own file, and for a
/// cook its settings, those of its folders and the files beside it.
std::uint64_t import_state(const AssetIndexEntry &entry,
                           ReimportPurpose purpose,
                           FolderStates &folders) noexcept {
  if (purpose == ReimportPurpose::Picture) {
    return content::file_signature(entry.osPath);
  }
  const auto [folder, isNew] = folders.try_emplace(entry.folder, 0U);
  if (isNew) {
    folder->second =
        content::folder_files_signature(entry.folder, &cook_could_read);
  }
  char sidecar[kMaxAssetIndexPath + 8U] = {};
  static_cast<void>(
      content::asset_sidecar_path(entry.osPath, sidecar, sizeof(sidecar)));
  const std::int64_t settings =
      content::import_settings_write_time(entry.osPath);
  return core::fnv1a_64_append_u64(folder->second +
                                       content::file_signature(entry.osPath) +
                                       content::file_signature(sidecar),
                                   static_cast<std::uint64_t>(settings));
}

} // namespace

ImportOutcome AssetImports::finish(const ReimportQueue &queue) noexcept {
  const ReimportJob *job = queue.find(job_);
  if ((job_ == 0U) ||
      ((job != nullptr) && ((job->state == ReimportState::Queued) ||
                            (job->state == ReimportState::Running)))) {
    return ImportOutcome::None;
  }
  const std::string source = std::exchange(running_, std::string());
  job_ = 0U;
  Attempt &attempt = attempts_[source];
  if ((job == nullptr) || (job->state == ReimportState::Failed)) {
    attempt.failure = (job != nullptr) ? job->message : "it did not finish";
    attempt.barred = (job != nullptr) &&
                     (job->purpose == ReimportPurpose::Import) &&
                     is_barred(job->source);
    return ImportOutcome::Ended;
  }
  attempt.failure.clear();
  ++imported_;
  if (job->purpose == ReimportPurpose::Picture) {
    static_cast<void>(set_asset_index_pictured(job->source));
    return ImportOutcome::Ended;
  }
  ++batchCount_;
  batchLast_ = source;
  return ImportOutcome::MadeFiles;
}

void AssetImports::update(ReimportQueue &queue, bool mayStart) noexcept {
  if (asset_index_built() && (generation_ != asset_index_generation())) {
    list();
  }
  if (mayStart && !noPacker_ && (job_ == 0U) && queue.idle()) {
    start_next(queue);
  }
}

void AssetImports::retry() noexcept {
  noPacker_ = false;
  std::erase_if(attempts_, [](const auto &tried) {
    return !tried.second.failure.empty();
  });
}

void AssetImports::list() noexcept {
  generation_ = asset_index_generation();
  next_ = 0U;
  waiting_.clear();
  std::vector<std::size_t> pictures{};
  std::map<std::string, Attempt, std::less<>> kept{};
  FolderStates folders{};
  for (std::size_t i = 0U; i < asset_index_count(); ++i) {
    const AssetIndexEntry &entry = *asset_index_entry(i);
    const std::optional<ReimportPurpose> purpose = missing_import(entry);
    if (!purpose.has_value()) {
      continue;
    }
    const auto tried = attempts_.find(entry.virtualPath);
    if ((tried != attempts_.end()) &&
        (tried->second.files == import_state(entry, *purpose, folders)) &&
        (!tried->second.barred || is_barred(entry.osPath))) {
      kept.insert(*tried);
      continue;
    }
    // A model cannot be used before its cook, and a texture can.
    ((*purpose == ReimportPurpose::Picture) ? pictures : waiting_).push_back(i);
  }
  waiting_.insert(waiting_.end(), pictures.begin(), pictures.end());
  attempts_ = std::move(kept);
}

void AssetImports::start_next(ReimportQueue &queue) noexcept {
  for (; next_ < waiting_.size(); ++next_) {
    const AssetIndexEntry &entry = *asset_index_entry(waiting_[next_]);
    const std::optional<ReimportPurpose> purpose = missing_import(entry);
    if (!purpose.has_value()) {
      continue;
    }
    const std::expected<std::uint32_t, ReimportRefusal> id =
        queue.request(entry.osPath, *purpose);
    if (!id.has_value() && (id.error() == ReimportRefusal::NoPacker)) {
      noPacker_ = true;
      core::log_path_diagnostic(core::LogLevel::Warning, kLogChannel,
                                entry.virtualPath, kNoPackerText);
      return;
    }
    FolderStates folders{};
    attempts_[entry.virtualPath] =
        Attempt{import_state(entry, *purpose, folders),
                id.has_value() ? "" : reimport_refusal_text(id.error())};
    if (id.has_value()) {
      job_ = *id;
      running_ = entry.virtualPath;
      ++next_;
      return;
    }
    core::log_path_diagnostic(core::LogLevel::Warning, kLogChannel,
                              entry.virtualPath,
                              reimport_refusal_text(id.error()));
  }
  log_batch();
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

bool AssetImports::idle() const noexcept {
  return (job_ == 0U) && (noPacker_ || (next_ >= waiting_.size()));
}

AssetImportStatus AssetImports::status() const noexcept {
  AssetImportStatus status{};
  status.left = (waiting_.size() - next_) + ((job_ != 0U) ? 1U : 0U);
  status.imported = imported_;
  for (const auto &[source, attempt] : attempts_) {
    status.failed += attempt.failure.empty() ? 0U : 1U;
  }
  status.running = running_.c_str();
  status.noPacker = noPacker_;
  return status;
}

std::vector<std::string> AssetImports::failed_sources() const {
  std::vector<std::string> failed{};
  for (const auto &[source, attempt] : attempts_) {
    if (!attempt.failure.empty()) {
      failed.push_back(source);
    }
  }
  return failed;
}

const char *AssetImports::failure(const char *source) const noexcept {
  const auto tried = attempts_.find(source);
  return ((tried != attempts_.end()) && !tried->second.failure.empty())
             ? tried->second.failure.c_str()
             : nullptr;
}

bool AssetImports::pending(const char *source) const noexcept {
  if ((job_ != 0U) && (running_ == source)) {
    return true;
  }
  if (generation_ != asset_index_generation()) {
    return false;
  }
  for (std::size_t i = next_; i < waiting_.size(); ++i) {
    if (std::strcmp(asset_index_entry(waiting_[i])->virtualPath, source) == 0) {
      return true;
    }
  }
  return false;
}

void AssetImports::reset() noexcept { *this = AssetImports{}; }

} // namespace engine::editor

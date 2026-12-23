// Implements when and how the editor takes in what changed in the project's
// asset folder, declared in editor_asset_refresh.h.

#include "editor_asset_refresh.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <imgui.h>

#include "editor_asset_imports.h"
#include "editor_asset_index.h"
#include "editor_asset_move_follow.h"
#include "editor_asset_refresh_state.h"
#include "editor_import_contents.h"
#include "editor_import_settings.h"
#include "editor_reimport.h"
#include "editor_session.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_references.h"
#include "engine/content/content_signature.h"
#include "engine/content/cook_contract.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/vfs.h"
#include "engine/engine.h"
#include "engine/runtime/editor_asset_service.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "assets";
constexpr std::uint64_t kSecondNs = 1000000000ULL;
/// How long the folder has to stay as it is before a change is taken in, and
/// how many times its own duration a look is kept apart from the one before,
/// so a large project spends at most a tenth of that time on them.
constexpr std::uint64_t kSettleNs = kSecondNs / 2ULL;
constexpr std::uint64_t kLookShare = 10ULL;
/// A change that goes on for this long is taken in as it is then.
constexpr std::uint64_t kLongestChangeNs = 60ULL * kSecondNs;
/// How long after a change was taken in to look again, for what was copied
/// meanwhile: the look that finds nothing new ends it.
constexpr std::uint64_t kLookAgainNs = 2ULL * kSecondNs;
/// How many times its own duration listing the folder again while imports are
/// left, or taking it in while a file in it is still being written, is kept
/// apart from the one before, so a large project spends at most a twentieth of
/// its time on it.
constexpr std::uint64_t kIndexShare = 20ULL;
/// How many assets whose file is gone are named one by one; the rest are only
/// counted, as when a folder that half the project uses was deleted.
constexpr std::size_t kNamedMissing = 16U;
/// How many copies given an identity of their own asset_refresh names.
constexpr std::size_t kNamedCopies = 16U;

bool scene_is_playing() noexcept {
  return editor_session().playState != PlayState::Stopped;
}

/// Lists the folder again, with what there is to import in it, and says when
/// it next may be while imports are left.
void rebuild_index(std::uint64_t nowNs) noexcept {
  EditorSession &session = editor_session();
  AssetRefreshState &state = session.assetRefresh;
  const std::uint64_t start = core::platform_ticks_ns();
  static_cast<void>(rebuild_asset_index());
  session.imports.update(session.reimport, false, nowNs);
  const std::uint64_t took = core::platform_ticks_ns() - start;
  state.indexBehind = false;
  state.indexAtNs = nowNs + took * kIndexShare;
}

/// Lets go of what is no longer in the project: the Assets panel lists the
/// nearest folder that still is, and a deleted file is not selected.
void leave_deleted_paths() noexcept {
  ContentBrowserState &browser = editor_session().contentBrowser;
  if ((browser.filter.folder[0] != '\0') &&
      !core::os_directory_exists(browser.filter.folder)) {
    std::filesystem::path folder(browser.filter.folder);
    const std::filesystem::path root(asset_index_root_folder());
    std::error_code ec{};
    while ((folder != root) && folder.has_relative_path() &&
           !std::filesystem::is_directory(folder, ec)) {
      folder = folder.parent_path();
    }
    const std::string shown =
        (folder == root) ? std::string() : folder.generic_string();
    std::snprintf(browser.filter.folder, sizeof(browser.filter.folder), "%s",
                  shown.c_str());
    content_browser_state_persist();
  }
  const char *selected = editor_session().selectedAssetPath;
  if ((selected[0] != '\0') && !core::os_file_exists(selected) &&
      !core::os_directory_exists(selected)) {
    select_asset("");
  }
}

void note_outside_move(const runtime::AssetMove &move,
                       void *userData) noexcept {
  static_cast<OutsideMoves *>(userData)->add(move.fromVirtualPath,
                                             move.toVirtualPath);
}

/// "<document>", or "<document> and <n> more" for an asset that several use.
std::string users_of(const content::MissingAsset &asset) {
  return (asset.documents < 2U)
             ? asset.document
             : asset.document + " and " + std::to_string(asset.documents - 1U) +
                   " more";
}

/// Names the assets that documents use though their file is gone, or with
/// `source` those it was cooked to, each once for as long as that is so. What
/// was loaded from one stays in use, so nothing else shows it before the
/// project is next opened.
void tell_missing_assets(const core::AssetGuid *source) {
  std::vector<content::AssetId> &told = editor_session().assetRefresh.missing;
  const std::vector<content::MissingAsset> missing =
      runtime::editor_missing_assets(source);
  if (source == nullptr) {
    std::erase_if(told, [&missing](content::AssetId id) {
      return std::none_of(
          missing.begin(), missing.end(),
          [id](const content::MissingAsset &asset) { return asset.id == id; });
    });
  }
  std::size_t news = 0U;
  for (const content::MissingAsset &asset : missing) {
    if (std::find(told.begin(), told.end(), asset.id) != told.end()) {
      continue;
    }
    told.push_back(asset.id);
    ++news;
    if (news <= kNamedMissing) {
      const std::string problem =
          "the asset that was here is gone, but " + users_of(asset) +
          ((asset.documents < 2U) ? " still uses it" : " still use it") +
          "; bring it back, or choose another asset there";
      core::log_path_diagnostic(core::LogLevel::Warning, kLogChannel,
                                asset.path.c_str(), problem.c_str());
    }
  }
  if (news > kNamedMissing) {
    char message[96] = {};
    std::snprintf(message, sizeof(message),
                  "assets that documents still use are gone: %zu more",
                  news - kNamedMissing);
    core::log_message(core::LogLevel::Warning, kLogChannel, message);
  }
}

/// Catalogues what the cook that wrote `output` made. A file may have another
/// name since, as one has that was left out when the rest of its source's were
/// renamed outside, so what the editor keeps by path follows. What the source
/// is no longer cooked to is told at once; what else is gone may only have
/// moved since the folder was last taken in.
void take_in_cook(const char *output) noexcept {
  OutsideMoves moves{};
  // A refusal or an identity conflict is logged by path; the cook itself
  // succeeded.
  static_cast<void>(
      runtime::editor_catalog_cook(output, &note_outside_move, &moves));
  if (!moves.empty()) {
    follow_outside_moves(moves);
  }
  const core::AssetGuid source = content::cook_stamp_source(
      (std::string(output) + content::kCookStampSuffix).c_str());
  if (core::asset_guid_is_valid(source)) {
    tell_missing_assets(&source);
  }
}

/// Plans the look after the folder was taken in at `nowNs`, which took
/// `tookNs`, for what `signature` says it held before. What `report` wrote is
/// no change. A file that was still being written changes nothing more once
/// it is done, so the folder counts as changed until every one was taken in.
void plan_next_look(const std::optional<std::uint64_t> &signature,
                    const runtime::AssetRefreshReport &report,
                    std::uint64_t nowNs, std::uint64_t tookNs) noexcept {
  AssetRefreshState &state = editor_session().assetRefresh;
  const bool whole = signature.has_value() && (report.beingWritten == 0U);
  state.taken =
      whole ? std::optional(*signature + report.signature) : std::nullopt;
  state.met.reset();
  state.takeInByNs = 0U;
  state.wasAway = false;
  state.lookAtNs =
      nowNs + tookNs +
      (whole ? kLookAgainNs : std::max(kLookAgainNs, tookNs * kIndexShare));
}

/// Takes the asset folder in. `signature` is the folder's, read before any
/// of its files is: one that changes meanwhile is found by the next look.
runtime::AssetRefreshReport
take_in(const std::optional<std::uint64_t> &signature,
        std::uint64_t nowNs) noexcept {
  AssetRefreshState &state = editor_session().assetRefresh;
  const std::uint64_t start = core::platform_ticks_ns();
  state.asked = false;
  OutsideMoves moves{};
  const runtime::AssetRefreshReport report =
      runtime::editor_refresh_assets(&note_outside_move, &moves);
  if (!moves.empty()) {
    follow_outside_moves(moves);
  }
  invalidate_import_settings_cache();
  invalidate_source_contents_cache();
  rebuild_index(nowNs);
  leave_deleted_paths();
  state.missingUntold = true;
  plan_next_look(signature, report, nowNs, core::platform_ticks_ns() - start);
  return report;
}

/// Takes the folder in as it is after the cook that is running, whose files
/// would be met half written.
runtime::AssetRefreshReport take_in_settled() noexcept {
  EditorSession &session = editor_session();
  session.reimport.settle(kReimportTimeoutNs);
  static_cast<void>(session.imports.finish(session.reimport));
  return take_in(content::content_signature(active_config().assetRoot),
                 core::platform_ticks_ns());
}

/// AssetRefreshState::takeInNow.
void take_in_now() noexcept { static_cast<void>(take_in_settled()); }

/// Whether to look at the folder this frame, or to take it in as asked.
bool look_is_due(std::uint64_t nowNs) noexcept {
  const EditorSession &session = editor_session();
  const AssetRefreshState &state = session.assetRefresh;
  if (state.asked) {
    return true;
  }
  // A drag would stutter.
  const bool dragging =
      (ImGui::GetCurrentContext() != nullptr) && ImGui::IsAnyMouseDown();
  // The imports change the folder, so one look after the last of them is
  // enough, but for what the author did elsewhere, and for a change that was
  // met: the imports wait until it has settled.
  return (state.lookAtNs != 0U) && (nowNs >= state.lookAtNs) && !dragging &&
         !scene_is_playing() &&
         (state.wasAway || state.met.has_value() ||
          session.imports.imported_all());
}

/// Whether the folder is, for all the editor knows, as it was last taken in,
/// and nothing is left that could make a file in it.
bool is_as_taken_in(std::uint64_t nowNs) noexcept {
  const EditorSession &session = editor_session();
  const AssetRefreshState &state = session.assetRefresh;
  return session.imports.idle() && session.reimport.idle() &&
         !state.met.has_value() &&
         ((state.lookAtNs == 0U) || (nowNs < state.lookAtNs));
}

/// Takes the folder in when an author asked, or when it changed and has
/// settled since.
void look(std::uint64_t nowNs) noexcept {
  AssetRefreshState &state = editor_session().assetRefresh;
  const std::uint64_t start = core::platform_ticks_ns();
  const std::optional<std::uint64_t> signature =
      content::content_signature(active_config().assetRoot);
  const std::uint64_t took = core::platform_ticks_ns() - start;
  const bool changed = signature.has_value() && (signature != state.taken);
  const bool settled =
      (signature == state.met) ||
      ((state.takeInByNs != 0U) && (nowNs >= state.takeInByNs));
  if (state.asked || (changed && settled)) {
    static_cast<void>(take_in(signature, nowNs));
    return;
  }
  if (changed) {
    state.met = signature;
    if (state.takeInByNs == 0U) {
      state.takeInByNs = nowNs + kLongestChangeNs;
    }
    state.lookAtNs = nowNs + took + std::max(kSettleNs, took * kLookShare);
    return;
  }
  state.met.reset();
  state.takeInByNs = 0U;
  state.wasAway = false;
  state.lookAtNs = 0U;
}

} // namespace

void note_assets_before_opening() noexcept {
  editor_session().assetRefresh.taken =
      content::content_signature(active_config().assetRoot);
}

void look_for_asset_changes() noexcept {
  editor_session().assetRefresh.wasAway = true;
  editor_session().assetRefresh.lookAtNs = 1U;
}

void request_asset_refresh() noexcept {
  editor_session().assetRefresh.asked = true;
  editor_session().imports.retry();
}

void update_project_assets(std::uint64_t nowNs) noexcept {
  EditorSession &session = editor_session();
  AssetRefreshState &state = session.assetRefresh;
  AssetImports &imports = session.imports;
  const bool cooked = session.reimport.update(nowNs);
  const ImportOutcome import = imports.finish(session.reimport);
  if (import == ImportOutcome::MadeFiles) {
    state.indexBehind = true;
  }
  if (cooked) {
    // What the cook's record lists.
    invalidate_source_contents_cache();
    if (import == ImportOutcome::None) {
      // An author's own cook: its sub-assets show at once.
      static_cast<void>(rebuild_asset_index());
    }
  }
  if (!has_open_project()) {
    return;
  }
  if (!state.started) {
    // The files were taken in while the project opened, and any of them may
    // have changed since.
    state.started = true;
    state.takeInNow = &take_in_now;
    session.reimport.take_in_with(&take_in_cook);
    look_for_asset_changes();
  }
  const bool playing = scene_is_playing();
  if (state.indexBehind && imports.imported_all() && (state.lookAtNs == 0U)) {
    // The last import is done: what it made is taken in whole.
    state.lookAtNs = 1U;
  }
  if (session.reimport.idle() && look_is_due(nowNs)) {
    look(nowNs);
  }
  if (state.indexBehind && !playing &&
      (imports.imported_all() || (nowNs >= state.indexAtNs))) {
    // What an import made shows without waiting for the folder to be taken in.
    rebuild_index(nowNs);
  }
  if (!asset_index_built()) {
    static_cast<void>(rebuild_asset_index());
  }
  // While a change settles, an import would unsettle it.
  imports.update(session.reimport, !playing && !state.met.has_value(), nowNs);
  if (state.missingUntold && is_as_taken_in(nowNs)) {
    state.missingUntold = false;
    tell_missing_assets(nullptr);
  }
}

namespace {

constexpr core::ConsoleCommandSpec kRefreshSpec{
    "asset_refresh",
    "Take in what was copied, edited, moved, renamed or deleted in the "
    "project's asset folder outside the editor, now, and name the copies that "
    "were given an identity of their own and the assets that are gone and "
    "still used; new sources, and those that changed since they were imported, "
    "are imported in the background",
    nullptr,
    0U,
    core::ConsoleValueType::Integer,
    "How many sources wait to be imported, or to be checked for changes since "
    "they were; asset_import_status follows them",
    false};

constexpr core::ConsoleCommandSpec kImportStatusSpec{
    "asset_import_status",
    "Report the background imports: how many sources are left to import or to "
    "check for changes since they were, the one running, how many were "
    "imported since the project was opened, and those that failed, each with "
    "why",
    nullptr,
    0U,
    core::ConsoleValueType::String,
    "importing, paused (while the scene plays), no_packer or idle",
    false};

/// How many failed sources asset_import_status tells of.
constexpr std::size_t kNamedFailedSources = 32U;

void print_count(const char *name, std::size_t count) noexcept {
  char line[96] = {};
  std::snprintf(line, sizeof(line), "%s: %zu", name, count);
  core::console_print(line);
}

/// Prints the first line of `why`, which leads with the reason.
void print_failure(const char *why) noexcept {
  char line[kReimportMessageBytes + 32U] = {};
  std::snprintf(line, sizeof(line), "failed_reason: %.*s",
                static_cast<int>(std::strcspn(why, "\r\n")), why);
  core::console_print(line);
}

/// Prints how many copies were given an identity of their own, and which.
void print_copies(const std::vector<content::IdentifiedCopy> &copies) {
  print_count("copies", copies.size());
  for (std::size_t i = 0U; i < std::min(copies.size(), kNamedCopies); ++i) {
    core::console_print(("copy: " + copies[i].path).c_str());
    core::console_print(("copy_of: " + copies[i].original).c_str());
  }
}

/// Prints how many assets documents use though their file is gone, and which.
void print_missing() {
  const std::vector<content::MissingAsset> missing =
      runtime::editor_missing_assets();
  print_count("missing", missing.size());
  for (std::size_t i = 0U; i < std::min(missing.size(), kNamedMissing); ++i) {
    core::console_print(("missing_asset: " + missing[i].path).c_str());
    core::console_print(("used_by: " + users_of(missing[i])).c_str());
  }
}

void refresh_command(const char *const *, int, void *) noexcept {
  if (!has_open_project()) {
    core::console_fail("asset_refresh: no project is open");
    return;
  }
  EditorSession &session = editor_session();
  session.imports.retry();
  const runtime::AssetRefreshReport report = take_in_settled();
  if (!report.ok) {
    core::console_fail("asset_refresh: the project's asset folder could not "
                       "be read, so nothing in it was taken in");
    return;
  }
  print_count("identified", report.identified);
  print_copies(report.copies);
  print_count("without_identity", report.failed);
  print_count("being_written", report.beingWritten);
  print_count("awaiting_cook", report.awaitingCook);
  print_count("unread_folders", report.unread);
  print_count("added", report.added);
  print_count("moved", report.moved);
  print_missing();
  session.imports.update(session.reimport, !scene_is_playing(),
                         core::platform_ticks_ns());
  core::console_return_integer(
      static_cast<std::int64_t>(session.imports.status().left));
}

void import_status_command(const char *const *, int, void *) noexcept {
  const AssetImports &imports = editor_session().imports;
  const AssetImportStatus status = imports.status();
  print_count("left", status.left);
  print_count("imported", status.imported);
  print_count("failed", status.failed);
  char line[kMaxAssetIndexPath + 32U] = {};
  if (status.running[0] != '\0') {
    std::snprintf(line, sizeof(line), "running: %s", status.running);
    core::console_print(line);
  }
  const std::vector<std::string> failed = imports.failed_sources();
  for (std::size_t i = 0U; i < std::min(failed.size(), kNamedFailedSources);
       ++i) {
    std::snprintf(line, sizeof(line), "failed_source: %s", failed[i].c_str());
    core::console_print(line);
    print_failure(imports.failure(failed[i].c_str()));
  }
  const bool paused = scene_is_playing() && (status.running[0] == '\0');
  core::console_return_string((status.left == 0U) ? "idle"
                              : status.noPacker   ? "no_packer"
                              : paused            ? "paused"
                                                  : "importing");
}

} // namespace

bool register_asset_refresh_commands() noexcept {
  const bool refresh =
      core::console_register(kRefreshSpec, &refresh_command, nullptr);
  const bool status = core::console_register(kImportStatusSpec,
                                             &import_status_command, nullptr);
  return refresh && status;
}

} // namespace engine::editor

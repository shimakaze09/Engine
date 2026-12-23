// Verifies the durable-replacement protocol behind every authored-file
// save (audit #338): the staged payload is flushed, synced and closed
// before the rename, the directory holding the new entry is synced
// after it, and each fault branch — a failed flush, sync, close or
// rename before the rename commits, a directory that cannot be opened
// or synced after it — reports the outcome its callers depend on. It
// also verifies the directory-creation companion (audit #357): each
// segment the engine creates on the way to a save has its parent synced
// before the next is made, so the commit's durability rests on a
// directory whose own entry reached storage. The filesystem operations
// are injected so those faults are exercised on the same functions
// core's commit path calls; the closing case of each half runs the
// production ops end to end.

#include "../test_harness.h"

#include "durable_replace.h"

#include "engine/core/atomic_file.h"
#include "engine/core/logging.h"

#include <cerrno>
#include <cstdio>
#ifdef _WIN32
#include <share.h>
#endif
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace {

using engine::core::detail::CreateDirectoryOutcome;
using engine::core::detail::DirectoryHandle;
using engine::core::detail::durable_create_directories;
using engine::core::detail::durable_prepare;
using engine::core::detail::durable_publish;
using engine::core::detail::durable_replace;
using engine::core::detail::kDirectoryDurabilityUnavailable;
using engine::core::detail::kInvalidDirectoryHandle;
using engine::core::detail::MakeDirectoryOutcome;
using engine::core::detail::parent_directory_of;
using engine::core::detail::ReplaceOps;
using engine::core::detail::ReplaceOutcome;
using engine::core::detail::SyncResult;

/// The step a recording op stands for, so an assertion can name the
/// order the durability argument rests on.
enum class Step : int {
  MakeDirectory,
  FileFlush,
  FileSync,
  FileClose,
  Rename,
  DirectoryOpen,
  DirectorySync,
  DirectoryClose,
  TemporaryRemove,
};

/// Records the steps the protocol issued and which one is set to fail.
/// A file-scope instance is the only way the C-linkage-style op
/// pointers in ReplaceOps can reach test state.
struct Recorder final {
  std::vector<Step> steps;
  Step failing = Step::TemporaryRemove;
  bool hasFailingStep = false;
  DirectoryHandle openResult = 7;
  bool renamed = false;
  bool temporaryRemoved = false;
  /// The paths make_directory was asked to create, in order, so a case
  /// can assert which segments the walk visited.
  std::vector<std::string> createdPaths;
  /// What make_directory reports; a case that needs a specific segment
  /// to already exist names it in existingPath.
  MakeDirectoryOutcome makeResult = MakeDirectoryOutcome::Created;
  std::string existingPath;
  /// Whether the table claims its rename lands the entry on storage.
  /// The fault cases leave it false so they keep exercising the
  /// parent-directory sync that POSIX depends on.
  bool renameIsDurable = false;
  /// What a payload sync that is not the injected failure reports.
  SyncResult fileSyncResult = SyncResult::Synced;

  /// Records the step and reports whether it is the injected failure.
  bool run(Step step) {
    steps.push_back(step);
    return !(hasFailingStep && (step == failing));
  }

  /// Arms the injected failure for one step.
  void fail_at(Step step) {
    failing = step;
    hasFailingStep = true;
  }
};

Recorder g_recorder{};

/// Compares the recorded step sequence against the expected order.
bool steps_are(const std::vector<Step> &expected) {
  return g_recorder.steps == expected;
}

/// The staged file the fake ops receive and never dereference; a real
/// stream so the protocol is handed the same kind of handle production
/// gives it. Closed and removed once, by main — std::tmpfile is avoided
/// deliberately: the Windows CRT creates its temporary in the drive
/// root, which fails outright for a user without write access there.
constexpr const char *kStagedFilePath = "durable_replace_test_stage.tmp";
std::FILE *g_stagedFile = nullptr;

/// Opens the staged stand-in in the working directory.
std::FILE *open_staged_file() {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, kStagedFilePath, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(kStagedFilePath, "wb");
#endif
  return file;
}

/// Records the segment the walk asked for and reports the outcome the
/// case armed — AlreadyExists for the one segment it names as present.
MakeDirectoryOutcome fake_make_directory(const char *path) noexcept {
  static_cast<void>(g_recorder.run(Step::MakeDirectory));
  g_recorder.createdPaths.emplace_back((path != nullptr) ? path : "");
  if (!g_recorder.existingPath.empty() && (path != nullptr) &&
      (g_recorder.existingPath == path)) {
    return MakeDirectoryOutcome::AlreadyExists;
  }
  return g_recorder.makeResult;
}

bool fake_flush(std::FILE *) noexcept { return g_recorder.run(Step::FileFlush); }
SyncResult fake_sync(std::FILE *) noexcept {
  return g_recorder.run(Step::FileSync) ? g_recorder.fileSyncResult
                                        : SyncResult::Failed;
}
bool fake_close(std::FILE *) noexcept { return g_recorder.run(Step::FileClose); }

/// Records the rename and reports the injected result.
bool fake_rename(const char *, const char *) noexcept {
  const bool ok = g_recorder.run(Step::Rename);
  g_recorder.renamed = ok;
  return ok;
}

/// Reports the handle the case under test arms, recording the attempt.
DirectoryHandle fake_open_directory(const char *) noexcept {
  static_cast<void>(g_recorder.run(Step::DirectoryOpen));
  return g_recorder.openResult;
}

bool fake_sync_directory(DirectoryHandle) noexcept {
  return g_recorder.run(Step::DirectorySync);
}

void fake_close_directory(DirectoryHandle) noexcept {
  static_cast<void>(g_recorder.run(Step::DirectoryClose));
}

/// Records that the staged temporary was discarded.
bool fake_remove(const char *) noexcept {
  g_recorder.temporaryRemoved = true;
  return g_recorder.run(Step::TemporaryRemove);
}

/// The recording table the injected-fault cases run through.
ReplaceOps recording_ops() noexcept {
  return ReplaceOps{&fake_make_directory,
                    &fake_flush,
                    &fake_sync,
                    &fake_close,
                    &fake_rename,
                    &fake_open_directory,
                    &fake_sync_directory,
                    &fake_close_directory,
                    &fake_remove,
                    g_recorder.renameIsDurable};
}

/// Resets the recorder before a case and returns the staged file.
std::FILE *begin_case() {
  g_recorder = Recorder{};
  return g_stagedFile;
}

/// Counts the durability errors core's commit path logged.
struct DurabilityLog final {
  int errors = 0;
};

/// Sink counting only the durability report commit emits.
void count_durability_errors(engine::core::LogLevel level, const char *channel,
                             const char *message, void *userData) noexcept {
  static_cast<void>(message);
  auto *log = static_cast<DurabilityLog *>(userData);
  if ((log != nullptr) && (level == engine::core::LogLevel::Error) &&
      (channel != nullptr) && (std::strcmp(channel, "core.atomic_file") == 0)) {
    ++log->errors;
  }
}

/// EXPECTATION (audit #338): a replacement whose every step succeeds
/// syncs the directory holding the new entry, and does it after the
/// rename — the ordering the durability claim rests on. On the base
/// revision the protocol stopped at Rename, so the three directory
/// steps are the regression this case pins.
void check_durable_ordering(engine::tests::TestContext &ctx) {
  std::FILE *file = begin_case();
  const ReplaceOps ops = recording_ops();

  const ReplaceOutcome outcome =
      durable_replace(file, "stage.tmp", "dest.json", ops);

  ctx.check(outcome == ReplaceOutcome::Durable, "successful replace is durable");
  ctx.check(steps_are({Step::FileFlush, Step::FileSync, Step::FileClose,
                       Step::Rename, Step::DirectoryOpen, Step::DirectorySync,
                       Step::DirectoryClose}),
            "payload is synced before the rename and the directory after it");
  ctx.check(!g_recorder.temporaryRemoved,
            "a committed replacement removes no temporary");
}

/// EXPECTATION: a directory that cannot be opened after the rename
/// leaves the replacement standing — the destination already holds the
/// new payload — and reports the degraded durability instead of a
/// failure the caller would read as "the old file survived".
void check_directory_open_failure(engine::tests::TestContext &ctx) {
  std::FILE *file = begin_case();
  g_recorder.openResult = kInvalidDirectoryHandle;
  const ReplaceOps ops = recording_ops();

  const ReplaceOutcome outcome =
      durable_replace(file, "stage.tmp", "dest.json", ops);

  ctx.check(outcome == ReplaceOutcome::ReplacedNotDurable,
            "directory-open failure reports a replaced, non-durable write");
  ctx.check(g_recorder.renamed, "the rename still committed");
  ctx.check(steps_are({Step::FileFlush, Step::FileSync, Step::FileClose,
                       Step::Rename, Step::DirectoryOpen}),
            "no sync is attempted on a directory that never opened");
  ctx.check(!g_recorder.temporaryRemoved,
            "a committed replacement removes no temporary");
}

/// EXPECTATION: a failing directory sync reports the same degraded
/// outcome and still releases the directory handle.
void check_directory_sync_failure(engine::tests::TestContext &ctx) {
  std::FILE *file = begin_case();
  g_recorder.fail_at(Step::DirectorySync);
  const ReplaceOps ops = recording_ops();

  const ReplaceOutcome outcome =
      durable_replace(file, "stage.tmp", "dest.json", ops);

  ctx.check(outcome == ReplaceOutcome::ReplacedNotDurable,
            "directory-sync failure reports a replaced, non-durable write");
  ctx.check(steps_are({Step::FileFlush, Step::FileSync, Step::FileClose,
                       Step::Rename, Step::DirectoryOpen, Step::DirectorySync,
                       Step::DirectoryClose}),
            "a failed directory sync still closes the handle");
}

/// EXPECTATION (#1187): a payload sync that only got as far as a weaker
/// primitive (Apple: F_FULLFSYNC refused, fsync done) does not stop the
/// replacement, still syncs the directory entry, and reports the result
/// not proven durable rather than Durable.
void check_degraded_payload_sync(engine::tests::TestContext &ctx) {
  std::FILE *file = begin_case();
  g_recorder.fileSyncResult = SyncResult::Degraded;
  const ReplaceOps ops = recording_ops();

  const ReplaceOutcome outcome =
      durable_replace(file, "stage.tmp", "dest.json", ops);

  ctx.check(outcome == ReplaceOutcome::ReplacedNotDurable,
            "a degraded payload sync reports a replaced, non-durable write");
  ctx.check(g_recorder.renamed, "the replacement still commits");
  ctx.check(steps_are({Step::FileFlush, Step::FileSync, Step::FileClose,
                       Step::Rename, Step::DirectoryOpen, Step::DirectorySync,
                       Step::DirectoryClose}),
            "the directory entry is still synced");
}

#ifndef _WIN32
// The descriptor syncs exist only on POSIX; Windows syncs through
// _commit and FlushFileBuffers.
/// The descriptor syncs the fake table runs: each records its call and
/// returns what the case armed, setting errno on a refusal.
struct DescriptorRecorder final {
  int fullCalls = 0;
  int plainCalls = 0;
  /// Results of successive calls; past the end, the last one repeats.
  std::vector<int> fullResults;
  std::vector<int> plainResults;
  int fullErrno = ENOTSUP;
  int plainErrno = EIO;
};

DescriptorRecorder g_descriptors{};

int next_result(const std::vector<int> &results, int call) {
  if (results.empty()) {
    return 0;
  }
  const std::size_t index = static_cast<std::size_t>(call);
  return (index < results.size()) ? results[index] : results.back();
}

int fake_full_sync(int) noexcept {
  const int result =
      next_result(g_descriptors.fullResults, g_descriptors.fullCalls++);
  if (result != 0) {
    errno = g_descriptors.fullErrno;
  }
  return result;
}

int fake_plain_sync(int) noexcept {
  const int result =
      next_result(g_descriptors.plainResults, g_descriptors.plainCalls++);
  if (result != 0) {
    errno = g_descriptors.plainErrno;
  }
  return result;
}
#endif

/// EXPECTATION (#1187): with a full sync (Apple's F_FULLFSYNC) the
/// descriptor sync uses it and nothing else; a filesystem that refuses it
/// gets fsync, reported Degraded; when fsync fails too it is Failed; a
/// platform with no full sync uses fsync and calls that Synced; and a
/// call a signal interrupts is retried, not reported.
void check_descriptor_sync(engine::tests::TestContext &ctx) {
#ifdef _WIN32
  static_cast<void>(ctx);
#else
  using engine::core::detail::DescriptorSyncOps;
  using engine::core::detail::sync_descriptor;
  const DescriptorSyncOps withFull{&fake_full_sync, &fake_plain_sync};
  const DescriptorSyncOps plainOnly{nullptr, &fake_plain_sync};

  g_descriptors = DescriptorRecorder{};
  ctx.check(sync_descriptor(3, withFull) == SyncResult::Synced,
            "a full sync that succeeds is Synced");
  ctx.check((g_descriptors.fullCalls == 1) && (g_descriptors.plainCalls == 0),
            "and needs no fsync");

  g_descriptors = DescriptorRecorder{};
  g_descriptors.fullResults = {-1};
  ctx.check(sync_descriptor(3, withFull) == SyncResult::Degraded,
            "a refused full sync falls back to fsync, Degraded");
  ctx.check(g_descriptors.plainCalls == 1, "fsync runs once");

  g_descriptors = DescriptorRecorder{};
  g_descriptors.fullResults = {-1};
  g_descriptors.plainResults = {-1};
  ctx.check(sync_descriptor(3, withFull) == SyncResult::Failed,
            "both refused is Failed");

  g_descriptors = DescriptorRecorder{};
  ctx.check(sync_descriptor(3, plainOnly) == SyncResult::Synced,
            "with no full sync, fsync is the strongest: Synced");

  g_descriptors = DescriptorRecorder{};
  g_descriptors.fullResults = {-1, 0};
  g_descriptors.fullErrno = EINTR;
  ctx.check(sync_descriptor(3, withFull) == SyncResult::Synced,
            "an interrupted full sync is retried");
  ctx.check((g_descriptors.fullCalls == 2) && (g_descriptors.plainCalls == 0),
            "and succeeds on the retry without falling back");

#ifdef __APPLE__
  const DescriptorSyncOps &production =
      engine::core::detail::production_descriptor_sync_ops();
  ctx.check(production.fullSync != nullptr,
            "Apple's production sync asks for F_FULLFSYNC");
#endif
#endif
}

/// EXPECTATION: a platform with no directory-sync primitive says so
/// explicitly (Windows) instead of reporting a durability it never
/// established, and attempts neither a sync nor a close.
void check_directory_durability_unavailable(engine::tests::TestContext &ctx) {
  std::FILE *file = begin_case();
  g_recorder.openResult = kDirectoryDurabilityUnavailable;
  const ReplaceOps ops = recording_ops();

  const ReplaceOutcome outcome =
      durable_replace(file, "stage.tmp", "dest.json", ops);

  ctx.check(outcome == ReplaceOutcome::ReplacedDurabilityUnavailable,
            "an unavailable directory sync is reported as such");
  ctx.check(steps_are({Step::FileFlush, Step::FileSync, Step::FileClose,
                       Step::Rename, Step::DirectoryOpen}),
            "no directory sync or close is attempted");
}

/// EXPECTATION: every fault before the rename fails the replacement,
/// leaves the destination untouched, discards the temporary, and still
/// closes the staged file. A failed flush skips the sync it would have
/// forced; a failed sync and a failed close both stop short of the
/// rename.
void check_pre_rename_faults(engine::tests::TestContext &ctx) {
  {
    std::FILE *file = begin_case();
    g_recorder.fail_at(Step::FileFlush);
    const ReplaceOutcome outcome =
        durable_replace(file, "stage.tmp", "dest.json", recording_ops());
    ctx.check(outcome == ReplaceOutcome::Failed, "a failed flush fails");
    ctx.check(steps_are({Step::FileFlush, Step::FileClose,
                         Step::TemporaryRemove}),
              "a failed flush skips the sync, closes, and discards the stage");
    ctx.check(!g_recorder.renamed, "a failed flush never renames");
  }
  {
    std::FILE *file = begin_case();
    g_recorder.fail_at(Step::FileSync);
    const ReplaceOutcome outcome =
        durable_replace(file, "stage.tmp", "dest.json", recording_ops());
    ctx.check(outcome == ReplaceOutcome::Failed, "a failed sync fails");
    ctx.check(steps_are({Step::FileFlush, Step::FileSync, Step::FileClose,
                         Step::TemporaryRemove}),
              "a failed sync closes and discards the stage without renaming");
  }
  {
    std::FILE *file = begin_case();
    g_recorder.fail_at(Step::FileClose);
    const ReplaceOutcome outcome =
        durable_replace(file, "stage.tmp", "dest.json", recording_ops());
    ctx.check(outcome == ReplaceOutcome::Failed, "a failed close fails");
    ctx.check(g_recorder.temporaryRemoved,
              "a failed close discards the stage");
    ctx.check(!g_recorder.renamed, "a failed close never renames");
  }
  {
    std::FILE *file = begin_case();
    g_recorder.fail_at(Step::Rename);
    const ReplaceOutcome outcome =
        durable_replace(file, "stage.tmp", "dest.json", recording_ops());
    ctx.check(outcome == ReplaceOutcome::Failed, "a failed rename fails");
    ctx.check(steps_are({Step::FileFlush, Step::FileSync, Step::FileClose,
                         Step::Rename, Step::TemporaryRemove}),
              "a failed rename discards the stage and touches no directory");
  }
}

/// EXPECTATION: a null staged file or path fails before any filesystem
/// operation runs, so a misuse cannot delete or rename anything.
void check_null_arguments(engine::tests::TestContext &ctx) {
  std::FILE *file = begin_case();
  const ReplaceOps ops = recording_ops();

  const bool allFailed =
      (durable_replace(nullptr, "stage.tmp", "dest.json", ops) ==
       ReplaceOutcome::Failed) &&
      (durable_replace(file, nullptr, "dest.json", ops) ==
       ReplaceOutcome::Failed) &&
      (durable_replace(file, "stage.tmp", nullptr, ops) ==
       ReplaceOutcome::Failed);

  ctx.check(allFailed, "null arguments fail the replacement");
  ctx.check(g_recorder.steps.empty(), "null arguments issue no filesystem step");
}

/// EXPECTATION: the directory whose entry gets synced is the one that
/// holds the destination, including for a bare name (the working
/// directory) and a root-level path.
void check_parent_directory_resolution(engine::tests::TestContext &ctx) {
  char buffer[64] = {};

  ctx.check(parent_directory_of(buffer, sizeof(buffer), "assets/scene.json") &&
                (std::strcmp(buffer, "assets") == 0),
            "a relative path resolves to its directory");
  ctx.check(parent_directory_of(buffer, sizeof(buffer), "a/b/c.json") &&
                (std::strcmp(buffer, "a/b") == 0),
            "a nested path keeps every leading component");
  ctx.check(parent_directory_of(buffer, sizeof(buffer), "scene.json") &&
                (std::strcmp(buffer, ".") == 0),
            "a bare name resolves to the working directory");
  ctx.check(parent_directory_of(buffer, sizeof(buffer), "/scene.json") &&
                (std::strcmp(buffer, "/") == 0),
            "a root-level path resolves to the root directory");

#ifdef _WIN32
  // A drive-rooted path holds its entry in the root, not in the drive's
  // current directory. The difference is not cosmetic: "C:" names a
  // directory that can be opened and synced successfully, so resolving
  // to it would sync an unrelated directory and report the save durable
  // on the strength of it (issue #358).
  ctx.check(parent_directory_of(buffer, sizeof(buffer), "C:/scene.json") &&
                (std::strcmp(buffer, "C:/") == 0),
            "a drive-rooted path resolves to the drive root");
  ctx.check(parent_directory_of(buffer, sizeof(buffer), "C:\\scene.json") &&
                (std::strcmp(buffer, "C:\\") == 0),
            "a backslash drive-rooted path keeps its separator");
  ctx.check(parent_directory_of(buffer, sizeof(buffer), "C:scene.json") &&
                (std::strcmp(buffer, "C:") == 0),
            "a drive-relative path resolves to that drive's directory");
  ctx.check(parent_directory_of(buffer, sizeof(buffer),
                                "\\\\server\\share\\scene.json") &&
                (std::strcmp(buffer, "\\\\server\\share") == 0),
            "a UNC path resolves to the share root that holds the entry");
#endif

  char tiny[3] = {};
  ctx.check(!parent_directory_of(tiny, sizeof(tiny), "assets/scene.json") &&
                (tiny[0] == '\0'),
            "a result that does not fit is refused, not truncated");
  ctx.check(!parent_directory_of(buffer, sizeof(buffer), nullptr) &&
                (buffer[0] == '\0'),
            "a null path is refused");
  ctx.check(!parent_directory_of(nullptr, sizeof(buffer), "a/b"),
            "a null destination is refused");
}

/// EXPECTATION: the production ops run the whole protocol against a real
/// filesystem — the public writer commits a file in a subdirectory, the
/// payload lands exactly, no durability degradation is reported, and the
/// protocol's outcome is exactly the one this platform can deliver:
/// Durable where a directory-sync primitive exists, and the explicit
/// ReplacedDurabilityUnavailable on Windows until #358 lands.
void check_production_path(engine::tests::TestContext &ctx) {
  const std::filesystem::path directory{"durable_replace_test_dir"};
  std::error_code ec{};
  std::filesystem::remove_all(directory, ec);
  if (!std::filesystem::create_directory(directory, ec) || ec) {
    ctx.fail("production case could not stage its directory");
    return;
  }

  const std::string destination =
      (directory / "authored.json").generic_string();
  const char *payload = "{\"durable\":true}";

  DurabilityLog log{};
  const bool loggingReady = engine::core::initialize_logging();
  const bool sinkReady =
      loggingReady && engine::core::log_register_sink(&count_durability_errors,
                                                      &log);

  const bool wrote = engine::core::atomic_write_file(destination.c_str(),
                                                     payload,
                                                     std::strlen(payload));

  if (sinkReady) {
    engine::core::log_unregister_sink(&count_durability_errors, &log);
  }
  if (loggingReady) {
    engine::core::shutdown_logging();
  }

  ctx.check(wrote, "the production writer commits through the protocol");
  ctx.check(std::filesystem::exists(destination, ec),
            "the destination exists after the commit");
  ctx.check(std::filesystem::file_size(destination, ec) ==
                std::strlen(payload),
            "the destination holds exactly the payload");
  ctx.check(sinkReady, "the durability sink was registered");
  ctx.check(log.errors == 0,
            "the real parent-directory sync reported no degradation");

  // `wrote && log.errors == 0` is not on its own evidence of a sync: a
  // durability-unavailable outcome once committed true and logged
  // nothing too. It no longer can — that outcome is logged since #358,
  // so log.errors above would catch it — but the exact outcome is still
  // asserted, because it is the only assertion that distinguishes a
  // real sync from a platform that quietly stopped attempting one.
  const std::string outcomeTemp =
      (directory / "outcome.json.staged").generic_string();
  const std::string outcomeDestination =
      (directory / "outcome.json").generic_string();
  std::FILE *staged = nullptr;
#ifdef _WIN32
  if (fopen_s(&staged, outcomeTemp.c_str(), "wb") != 0) {
    staged = nullptr;
  }
#else
  staged = std::fopen(outcomeTemp.c_str(), "wb");
#endif
  if (staged == nullptr) {
    ctx.fail("the production-ops case could not stage its file");
    std::filesystem::remove_all(directory, ec);
    return;
  }
  static_cast<void>(std::fputs(payload, staged));

  const ReplaceOutcome outcome =
      durable_replace(staged, outcomeTemp.c_str(), outcomeDestination.c_str(),
                      engine::core::detail::production_replace_ops());

  // Both platforms now reach Durable, by different routes: POSIX syncs
  // the parent after the rename, Windows uses a write-through move that
  // lands the entry itself (issue #358).
  ctx.check(outcome == ReplaceOutcome::Durable,
            "the production ops report a durable replacement");
  ctx.check(std::filesystem::exists(outcomeDestination, ec),
            "the production ops replaced the destination");

  std::filesystem::remove_all(directory, ec);
}

/// EXPECTATION (audit #358): the boundaries a save actually meets on the
/// production path — a destination that is absent, one that is present,
/// the same destination replaced over and over, and one another handle
/// holds open. The last is the authored-data case that matters: whatever
/// the platform decides, a replacement that does not commit must leave
/// the previous file's bytes exactly as they were.
void check_production_replacement_boundaries(engine::tests::TestContext &ctx) {
  const std::filesystem::path directory{"durable_replace_boundary_dir"};
  std::error_code ec{};
  std::filesystem::remove_all(directory, ec);
  if (!std::filesystem::create_directory(directory, ec) || ec) {
    ctx.fail("the boundary case could not stage its directory");
    return;
  }
  const std::string destination = (directory / "authored.json").generic_string();

  // Absent, then present, then repeated: each commit must land its own
  // payload, so a stale read would show up as the wrong byte count.
  bool everyCommitLanded = true;
  for (int i = 0; i < 4; ++i) {
    const std::string payload(static_cast<std::size_t>(i) + 1U, 'x');
    if (!engine::core::atomic_write_file(destination.c_str(), payload.data(),
                                         payload.size())) {
      everyCommitLanded = false;
      break;
    }
    if (std::filesystem::file_size(destination, ec) != payload.size()) {
      everyCommitLanded = false;
      break;
    }
  }
  ctx.check(everyCommitLanded,
            "absent, present and repeated replacement each land their payload");

  // No staged temporary may outlive a committed replacement.
  std::size_t leftovers = 0U;
  for (const auto &entry : std::filesystem::directory_iterator(directory, ec)) {
    if (entry.path().filename().generic_string().find(".new.") !=
        std::string::npos) {
      ++leftovers;
    }
  }
  ctx.check(leftovers == 0U, "repeated replacement leaves no staged temporary");

  // A destination another handle holds with no sharing granted. Windows
  // refuses the move; POSIX renames over it. Either way the file that is
  // there afterwards must be a whole, valid one.
  const char *guarded = "guarded-payload";
  const bool seeded = engine::core::atomic_write_file(
      destination.c_str(), guarded, std::strlen(guarded));
  ctx.check(seeded, "the held-open case seeded its destination");

#ifdef _WIN32
  std::FILE *held = _fsopen(destination.c_str(), "rb", _SH_DENYRW);
  if (held == nullptr) {
    ctx.fail("the held-open case could not hold the destination");
  } else {
    const char *replacement = "replacement";
    const bool wrote = engine::core::atomic_write_file(
        destination.c_str(), replacement, std::strlen(replacement));
    std::fclose(held);
    ctx.check(!wrote,
              "a replacement blocked by an open handle reports failure");
    ctx.check(std::filesystem::file_size(destination, ec) ==
                  std::strlen(guarded),
              "the previous authored file survives a blocked replacement");
    std::size_t staged = 0U;
    for (const auto &entry : std::filesystem::directory_iterator(directory, ec)) {
      if (entry.path().filename().generic_string().find(".new.") !=
          std::string::npos) {
        ++staged;
      }
    }
    ctx.check(staged == 0U, "a blocked replacement discards its temporary");
  }
#else
  const char *replacement = "replacement";
  ctx.check(engine::core::atomic_write_file(destination.c_str(), replacement,
                                            std::strlen(replacement)),
            "POSIX renames over a destination another handle holds open");
#endif

  std::filesystem::remove_all(directory, ec);
}

/// EXPECTATION (audit #357): creating the directory a save commits into
/// syncs the parent that now carries each new entry, and does it right
/// after the segment is created — so the whole path from an already
/// durable ancestor down to the destination is durable before any file
/// is written into it. On the base revision no directory-creation
/// protocol existed at all (callers issued a bare mkdir per segment and
/// synced nothing), so every DirectorySync step here is the regression
/// this case pins.
void check_directory_creation_ordering(engine::tests::TestContext &ctx) {
  begin_case();
  const ReplaceOps ops = recording_ops();

  const CreateDirectoryOutcome outcome =
      durable_create_directories("a/b/c", ops);

  ctx.check(outcome == CreateDirectoryOutcome::Durable,
            "a fully created path is durable");
  ctx.check(steps_are({Step::MakeDirectory, Step::DirectoryOpen,
                       Step::DirectorySync, Step::DirectoryClose,
                       Step::MakeDirectory, Step::DirectoryOpen,
                       Step::DirectorySync, Step::DirectoryClose,
                       Step::MakeDirectory, Step::DirectoryOpen,
                       Step::DirectorySync, Step::DirectoryClose}),
            "each created segment syncs its parent before the next is made");
  ctx.check(g_recorder.createdPaths ==
                std::vector<std::string>{"a", "a/b", "a/b/c"},
            "the walk creates each prefix in order, from the outermost in");
}

/// EXPECTATION: a path already present in full creates nothing and so
/// syncs nothing — the durability of an existing directory is not this
/// call's to establish, and paying for a sync per save would be a cost
/// with no entry to make durable.
void check_directory_creation_already_exists(engine::tests::TestContext &ctx) {
  begin_case();
  g_recorder.makeResult = MakeDirectoryOutcome::AlreadyExists;

  const CreateDirectoryOutcome outcome =
      durable_create_directories("a/b/c", recording_ops());

  ctx.check(outcome == CreateDirectoryOutcome::AlreadyExists,
            "an existing path reports that nothing was created");
  ctx.check(steps_are({Step::MakeDirectory, Step::MakeDirectory,
                       Step::MakeDirectory}),
            "an existing path issues no sync work");
}

/// EXPECTATION: only the newly created segment costs a sync when the
/// leading segments were already there — the common shape of a fresh
/// profile directory under an existing home or config root.
void check_directory_creation_partial(engine::tests::TestContext &ctx) {
  begin_case();
  g_recorder.existingPath = "a";

  const CreateDirectoryOutcome outcome =
      durable_create_directories("a/b", recording_ops());

  ctx.check(outcome == CreateDirectoryOutcome::Durable,
            "a partially created path is durable");
  ctx.check(steps_are({Step::MakeDirectory, Step::MakeDirectory,
                       Step::DirectoryOpen, Step::DirectorySync,
                       Step::DirectoryClose}),
            "the segment that already existed is not synced");
}

/// EXPECTATION: a parent that cannot be opened or synced is reported as
/// a created-but-not-durable path rather than swallowed. The directory
/// stands either way, so neither branch may report Failed — a caller
/// would take that as "no directory" and refuse a save that would in
/// fact succeed.
void check_directory_creation_sync_faults(engine::tests::TestContext &ctx) {
  {
    begin_case();
    g_recorder.openResult = kInvalidDirectoryHandle;
    const CreateDirectoryOutcome outcome =
        durable_create_directories("a/b", recording_ops());
    ctx.check(outcome == CreateDirectoryOutcome::CreatedNotDurable,
              "a parent that cannot be opened reports degraded durability");
    ctx.check(steps_are({Step::MakeDirectory, Step::DirectoryOpen,
                         Step::MakeDirectory, Step::DirectoryOpen}),
              "no sync is attempted on a parent that never opened, and the "
              "walk still finishes the path");
  }
  {
    begin_case();
    g_recorder.fail_at(Step::DirectorySync);
    const CreateDirectoryOutcome outcome =
        durable_create_directories("a/b", recording_ops());
    ctx.check(outcome == CreateDirectoryOutcome::CreatedNotDurable,
              "a failing parent sync reports degraded durability");
    ctx.check(g_recorder.createdPaths ==
                  std::vector<std::string>{"a", "a/b"},
              "a failed sync still creates the rest of the path");
  }
  {
    begin_case();
    g_recorder.openResult = kDirectoryDurabilityUnavailable;
    const CreateDirectoryOutcome outcome =
        durable_create_directories("a/b", recording_ops());
    ctx.check(outcome == CreateDirectoryOutcome::CreatedDurabilityUnavailable,
              "a platform with no directory-sync primitive says so");
    ctx.check(steps_are({Step::MakeDirectory, Step::DirectoryOpen,
                         Step::MakeDirectory, Step::DirectoryOpen}),
              "no sync or close is attempted where the primitive is absent");
  }
}

/// EXPECTATION: a segment that cannot be created fails the whole call
/// and stops the walk — the destination directory does not exist, so the
/// commit that would follow must not be attempted.
void check_directory_creation_failure(engine::tests::TestContext &ctx) {
  begin_case();
  g_recorder.makeResult = MakeDirectoryOutcome::Failed;

  const CreateDirectoryOutcome outcome =
      durable_create_directories("a/b/c", recording_ops());

  ctx.check(outcome == CreateDirectoryOutcome::Failed,
            "a segment that cannot be created fails the call");
  ctx.check(g_recorder.createdPaths == std::vector<std::string>{"a"},
            "the walk stops at the first failure instead of pressing on");
}

/// EXPECTATION: the shapes that name no creatable segment are stepped
/// over rather than handed to mkdir — an absolute path's leading
/// separator, a repeated or trailing separator, a Windows drive
/// designator — and a path with nothing to walk is refused outright.
void check_directory_creation_path_shapes(engine::tests::TestContext &ctx) {
  {
    begin_case();
    static_cast<void>(durable_create_directories("/a/b", recording_ops()));
    ctx.check(g_recorder.createdPaths ==
                  std::vector<std::string>{"/a", "/a/b"},
              "an absolute path's leading separator names no segment");
  }
  {
    begin_case();
    static_cast<void>(durable_create_directories("a//b/", recording_ops()));
    ctx.check(g_recorder.createdPaths ==
                  std::vector<std::string>{"a", "a//b"},
              "repeated and trailing separators create no empty segment");
  }
  {
    begin_case();
    static_cast<void>(durable_create_directories("C:/a", recording_ops()));
    ctx.check(g_recorder.createdPaths == std::vector<std::string>{"C:/a"},
              "a drive designator is stepped over, not created");
  }
  {
    // The walk and parent_directory_of must agree on what ends a
    // segment, because the walk hands that function the prefixes it
    // builds. A backslash is a separator only where the platform says
    // so; splitting on it under POSIX would create a directory the
    // caller never named.
    begin_case();
    static_cast<void>(durable_create_directories("a\\b", recording_ops()));
#ifdef _WIN32
    const std::vector<std::string> expected{"a", "a\\b"};
    const char *expectation = "a backslash separates segments on Windows";
    const char *expectedParent = "a";
#else
    const std::vector<std::string> expected{"a\\b"};
    const char *expectation =
        "a backslash is an ordinary POSIX filename character, not a split";
    const char *expectedParent = ".";
#endif
    // createdPaths pins the walk's half of the agreement; the parent
    // this resolves to pins the other half, so it is the exact answer
    // for this platform — accepting the other platform's answer would
    // let a regression in either function pass unnoticed.
    ctx.check(g_recorder.createdPaths == expected, expectation);

    char parent[64] = {};
    ctx.check(parent_directory_of(parent, sizeof(parent),
                                  g_recorder.createdPaths.back().c_str()),
              "the deepest created prefix resolves a parent");
    ctx.check(std::strcmp(parent, expectedParent) == 0,
              "that parent is the directory the prefix really sits in");
  }
  {
    begin_case();
    const CreateDirectoryOutcome rootOutcome =
        durable_create_directories("/", recording_ops());
    ctx.check(rootOutcome == CreateDirectoryOutcome::AlreadyExists,
              "the filesystem root has nothing to create");
    ctx.check(g_recorder.steps.empty(), "the root issues no filesystem step");
  }
  {
    begin_case();
    const ReplaceOps ops = recording_ops();
    const bool refused =
        (durable_create_directories(nullptr, ops) ==
         CreateDirectoryOutcome::Failed) &&
        (durable_create_directories("", ops) == CreateDirectoryOutcome::Failed);
    ctx.check(refused, "a null or empty path is refused");
    ctx.check(g_recorder.steps.empty(),
              "a refused path issues no filesystem step");
  }
  {
    begin_case();
    const std::string tooLong(1024U, 'x');
    ctx.check(durable_create_directories(tooLong.c_str(), recording_ops()) ==
                  CreateDirectoryOutcome::Failed,
              "a path that does not fit is refused, not truncated");
    ctx.check(g_recorder.steps.empty(),
              "an over-long path issues no filesystem step");
  }
}

/// EXPECTATION: the production ops create a real multi-segment path and
/// report exactly the durability this platform delivers, and a second
/// call over the same path reports that it created nothing. The name
/// taken by a plain file is the boundary that separates "already there"
/// from "cannot be created": mkdir reports EEXIST for both, and treating
/// the file as a directory would let a save be attempted into a path
/// that can never hold it.
void check_directory_creation_production(engine::tests::TestContext &ctx) {
  const std::filesystem::path root{"durable_create_test_dir"};
  std::error_code ec{};
  std::filesystem::remove_all(root, ec);

  const std::string nested = (root / "profile" / "saves").generic_string();
  const CreateDirectoryOutcome created = durable_create_directories(
      nested.c_str(), engine::core::detail::production_replace_ops());

  // The working directory the suite runs in is writable on both
  // platforms, so each created segment's parent can be opened and
  // synced (issue #358 supplied the Windows primitive).
  ctx.check(created == CreateDirectoryOutcome::Durable,
            "the production ops sync each created directory's parent");
  ctx.check(std::filesystem::is_directory(nested, ec),
            "the production ops created the whole path");

  const CreateDirectoryOutcome again = durable_create_directories(
      nested.c_str(), engine::core::detail::production_replace_ops());
  ctx.check(again == CreateDirectoryOutcome::AlreadyExists,
            "a second call over the same path creates nothing");

  const std::string occupied = (root / "occupied").generic_string();
  const char *payload = "{}";
  const bool staged =
      engine::core::atomic_write_file(occupied.c_str(), payload, 2U);
  ctx.check(staged, "the occupied-name case staged its file");
  const std::string throughFile = (occupied + "/child");
  ctx.check(durable_create_directories(
                throughFile.c_str(),
                engine::core::detail::production_replace_ops()) ==
                CreateDirectoryOutcome::Failed,
            "a name held by a plain file fails instead of passing as a "
            "directory that already exists");

  std::filesystem::remove_all(root, ec);
}

/// Reads a whole small file into a string; empty when it cannot be read.
std::string read_small_file(const std::string &path) {
  std::string contents{};
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path.c_str(), "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path.c_str(), "rb");
#endif
  if (file == nullptr) {
    return contents;
  }
  char buffer[64] = {};
  const std::size_t count = std::fread(buffer, 1U, sizeof(buffer), file);
  static_cast<void>(std::fclose(file));
  contents.assign(buffer, count);
  return contents;
}

/// EXPECTATION: the production rename and remove primitives keep the
/// contract the protocol relies on, over the caller's char buffer and a
/// real filesystem: the rename replaces an existing destination in one
/// step and consumes the staged temporary; a rename whose source is gone
/// reports failure and leaves the destination as it was; removing the
/// temporary succeeds once and reports false thereafter. These are the
/// platform calls the protocol's commit and abort paths issue in place
/// of std::filesystem, so their semantics are pinned here rather than
/// inherited.
void check_production_primitives(engine::tests::TestContext &ctx) {
  const ReplaceOps &ops = engine::core::detail::production_replace_ops();
  const std::filesystem::path root{"durable_primitive_test_dir"};
  std::error_code ec{};
  std::filesystem::remove_all(root, ec);
  if (!std::filesystem::create_directory(root, ec) || ec) {
    ctx.fail("the primitive case could not stage its directory");
    return;
  }

  const std::string destination = (root / "scene.json").generic_string();
  const std::string staged = (root / "scene.json.new").generic_string();
  ctx.check(engine::core::atomic_write_file(destination.c_str(), "old", 3U),
            "the primitive case staged its existing destination");
  ctx.check(engine::core::atomic_write_file(staged.c_str(), "new", 3U),
            "the primitive case staged its temporary");

  ctx.check(ops.rename_file(staged.c_str(), destination.c_str()),
            "the rename replaces an existing destination");
  ctx.check(read_small_file(destination) == "new",
            "the destination holds the staged payload after the rename");
  ctx.check(!std::filesystem::exists(staged, ec),
            "the rename consumed the staged temporary");

  ctx.check(!ops.rename_file(staged.c_str(), destination.c_str()),
            "a rename whose source is gone reports failure");
  ctx.check(read_small_file(destination) == "new",
            "a failed rename leaves the destination as it was");

  ctx.check(ops.remove_file(destination.c_str()),
            "removing a present file reports success");
  ctx.check(!std::filesystem::exists(destination, ec),
            "the removed file is gone");
  ctx.check(!ops.remove_file(destination.c_str()),
            "removing an absent file reports failure");

  std::filesystem::remove_all(root, ec);
}

/// EXPECTATION (audit #358): a table whose rename lands the entry on
/// storage reports Durable without opening or syncing the parent. The
/// distinction matters beyond saving two calls: a network share refuses
/// the directory sync outright, so attempting it would downgrade a
/// replacement the rename already made durable into a reported
/// degradation.
void check_rename_is_durable_skips_directory_sync(
    engine::tests::TestContext &ctx) {
  std::FILE *file = begin_case();
  g_recorder.renameIsDurable = true;
  const ReplaceOps ops = recording_ops();

  const ReplaceOutcome outcome =
      durable_replace(file, "stage.tmp", "dest.json", ops);

  ctx.check(outcome == ReplaceOutcome::Durable,
            "a self-durable rename reports a durable replacement");
  ctx.check(steps_are({Step::FileFlush, Step::FileSync, Step::FileClose,
                       Step::Rename}),
            "a self-durable rename issues no directory step");
  ctx.check(g_recorder.renamed, "the rename still committed");

  // The claim governs only a rename that succeeded: a failed one still
  // leaves the destination untouched and reports the failure.
  std::FILE *second = begin_case();
  g_recorder.renameIsDurable = true;
  g_recorder.fail_at(Step::Rename);
  const ReplaceOps failingOps = recording_ops();
  const ReplaceOutcome failed =
      durable_replace(second, "stage.tmp", "dest.json", failingOps);
  ctx.check(failed == ReplaceOutcome::Failed,
            "a failed self-durable rename still reports failure");
  ctx.check(g_recorder.temporaryRemoved,
            "a failed self-durable rename discards the temporary");
}

/// EXPECTATION (audit #358, folded from #572): the two segments of a
/// Windows UNC root are stepped over rather than created. Neither can
/// be: the server segment alone is not a complete path and mkdir
/// refuses it with something other than EEXIST, which the walk reads as
/// "this path cannot be reached" — so before this, a save under a
/// redirected roaming profile created nothing and saved nothing.
void check_unc_root_segments_are_skipped(engine::tests::TestContext &ctx) {
#ifdef _WIN32
  begin_case();
  const ReplaceOps ops = recording_ops();

  const CreateDirectoryOutcome outcome = durable_create_directories(
      "\\\\server\\share\\profile\\saves", ops);

  ctx.check(outcome == CreateDirectoryOutcome::Durable,
            "a UNC path creates its segments instead of reporting Failed");
  ctx.check(g_recorder.createdPaths ==
                std::vector<std::string>{"\\\\server\\share\\profile",
                                         "\\\\server\\share\\profile\\saves"},
            "the server and share segments are never handed to mkdir");

  // A forward-slash UNC path is the same root and is skipped the same
  // way; Windows accepts either separator.
  begin_case();
  const ReplaceOps slashOps = recording_ops();
  static_cast<void>(
      durable_create_directories("//server/share/profile", slashOps));
  ctx.check(g_recorder.createdPaths ==
                std::vector<std::string>{"//server/share/profile"},
            "a forward-slash UNC root is skipped the same way");

  // A path with only the root names nothing to create at all.
  begin_case();
  const ReplaceOps rootOps = recording_ops();
  const CreateDirectoryOutcome rootOnly =
      durable_create_directories("\\\\server\\share", rootOps);
  ctx.check(rootOnly == CreateDirectoryOutcome::AlreadyExists,
            "a bare UNC share root creates nothing");
  ctx.check(g_recorder.createdPaths.empty(),
            "a bare UNC share root issues no mkdir");

  // The extended-length and device prefixes also open with two
  // separators, but their second segment is a real directory. Skipping
  // it would step over a segment the save needs created, so they are
  // excluded from the UNC rule: the first segment is still offered to
  // mkdir, which refuses it, and the walk reports that rather than
  // quietly creating only part of the path.
  begin_case();
  const ReplaceOps extendedOps = recording_ops();
  g_recorder.makeResult = MakeDirectoryOutcome::Failed;
  const CreateDirectoryOutcome extended =
      durable_create_directories("\\\\?\\C:\\Users\\hopper", extendedOps);
  ctx.check(extended == CreateDirectoryOutcome::Failed,
            "an extended-length prefix is refused, not partly created");
  ctx.check(g_recorder.createdPaths ==
                std::vector<std::string>{"\\\\?"},
            "an extended-length prefix never skips a real segment");
#else
  static_cast<void>(ctx);
#endif
}

/// EXPECTATION: the protocol's halves are its steps parted before the
/// rename. The first touches no destination, the second starts with the
/// rename, and is refused what the first could not do.
void check_halves(engine::tests::TestContext &ctx) {
  const std::vector<Step> prepares = {Step::FileFlush, Step::FileSync,
                                      Step::FileClose};
  std::FILE *file = begin_case();
  const SyncResult prepared = durable_prepare(file, "a.tmp", recording_ops());
  ctx.check((prepared == SyncResult::Synced) && steps_are(prepares),
            "the first half flushes, syncs and closes, and no more");
  static_cast<void>(begin_case());
  ctx.check((durable_publish("a.tmp", "a", prepared, recording_ops()) ==
             ReplaceOutcome::Durable) &&
                steps_are({Step::Rename, Step::DirectoryOpen,
                           Step::DirectorySync, Step::DirectoryClose}),
            "the second renames and syncs the entry");

  for (const Step fault : prepares) {
    file = begin_case();
    g_recorder.fail_at(fault);
    ctx.check((durable_prepare(file, "a.tmp", recording_ops()) ==
               SyncResult::Failed) &&
                  g_recorder.temporaryRemoved,
              "a failed first half removes the temporary");
  }
  static_cast<void>(begin_case());
  ctx.check((durable_publish("a.tmp", "a", SyncResult::Failed,
                             recording_ops()) == ReplaceOutcome::Failed) &&
                g_recorder.steps.empty(),
            "and there is no second one after it");
  static_cast<void>(begin_case());
  g_recorder.fail_at(Step::Rename);
  ctx.check((durable_publish("a.tmp", "a", prepared, recording_ops()) ==
             ReplaceOutcome::Failed) &&
                g_recorder.temporaryRemoved,
            "a failed rename removes it too");

  file = begin_case();
  g_recorder.fileSyncResult = SyncResult::Degraded;
  const SyncResult weaker = durable_prepare(file, "a.tmp", recording_ops());
  ctx.check((weaker == SyncResult::Degraded) &&
                (durable_publish("a.tmp", "a", weaker, recording_ops()) ==
                 ReplaceOutcome::ReplacedNotDurable),
            "a weaker sync in the first is reported by the second");

  file = begin_case();
  ctx.check((durable_prepare(nullptr, "a.tmp", recording_ops()) ==
             SyncResult::Failed) &&
                (durable_prepare(file, nullptr, recording_ops()) ==
                 SyncResult::Failed) &&
                (durable_publish(nullptr, "a", prepared, recording_ops()) ==
                 ReplaceOutcome::Failed) &&
                (durable_publish("a.tmp", nullptr, prepared, recording_ops()) ==
                 ReplaceOutcome::Failed) &&
                g_recorder.steps.empty(),
            "a null argument touches nothing");
}

} // namespace

/// Runs this executable or test program.
int main() {
  engine::tests::TestContext ctx{};

  g_stagedFile = open_staged_file();
  if (g_stagedFile == nullptr) {
    ctx.fail("the staged file stand-in could not be opened");
    return ctx.finish("durable_replace_test");
  }

  check_durable_ordering(ctx);
  check_directory_open_failure(ctx);
  check_directory_sync_failure(ctx);
  check_degraded_payload_sync(ctx);
  check_descriptor_sync(ctx);
  check_directory_durability_unavailable(ctx);
  check_pre_rename_faults(ctx);
  check_null_arguments(ctx);
  check_halves(ctx);
  check_parent_directory_resolution(ctx);
  check_production_path(ctx);
  check_production_replacement_boundaries(ctx);
  check_directory_creation_ordering(ctx);
  check_directory_creation_already_exists(ctx);
  check_directory_creation_partial(ctx);
  check_directory_creation_sync_faults(ctx);
  check_directory_creation_failure(ctx);
  check_directory_creation_path_shapes(ctx);
  check_directory_creation_production(ctx);
  check_rename_is_durable_skips_directory_sync(ctx);
  check_unc_root_segments_are_skipped(ctx);
  check_production_primitives(ctx);

  static_cast<void>(std::fclose(g_stagedFile));
  g_stagedFile = nullptr;
  std::error_code stageEc{};
  std::filesystem::remove(kStagedFilePath, stageEc);

  return ctx.finish("durable_replace_test");
}

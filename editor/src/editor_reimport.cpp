// Implements the editor's reimport queue and its console commands,
// declared in editor_reimport.h.

#include "editor_reimport.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "engine/content/asset_type_table.h"
#include "engine/content/cook_contract.h"
#include "engine/core/app_content.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/vfs.h"
#include "engine/runtime/editor_asset_service.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.reimport";

#if defined(_WIN32)
constexpr const char *kPackerName = "asset_packer.exe";
#else
constexpr const char *kPackerName = "asset_packer";
#endif

/// The suffix a cook of `sourcePath` gives its primary output, or nullptr
/// when the path is not the source form of a type the packer cooks to a
/// file of its own. A shader has none: it cooks through its manifest,
/// every variant at once.
const char *cooked_suffix(const char *sourcePath) noexcept {
  const content::AssetClassification classification =
      content::classify_asset_path(sourcePath);
  const content::AssetTypeDescriptor &type =
      content::asset_type_descriptor(classification.tag);
  if (!classification.source ||
      (type.policy != content::AssetSourcePolicy::Cooked) ||
      (type.cookedSuffixCount == 0U)) {
    return nullptr;
  }
  return type.cookedSuffixes[0];
}

/// `sourcePath` with its extension replaced by `suffix`: where a source
/// never cooked before gets its primary output. False when it has no
/// extension or the result does not fit.
bool default_output(const char *sourcePath, const char *suffix, char *out,
                    std::size_t size) noexcept {
  const char *slash = std::strrchr(sourcePath, '/');
  const char *backslash = std::strrchr(sourcePath, '\\');
  if ((slash == nullptr) || ((backslash != nullptr) && (backslash > slash))) {
    slash = backslash;
  }
  const char *dot = std::strrchr(sourcePath, '.');
  if ((dot == nullptr) || ((slash != nullptr) && (dot < slash))) {
    return false;
  }
  const int written =
      std::snprintf(out, size, "%.*s%s", static_cast<int>(dot - sourcePath),
                    sourcePath, suffix);
  return (written > 0) && (static_cast<std::size_t>(written) < size);
}

/// Copies the last bytes of `text` that fit `out`, from a line start when
/// it is cut, without the trailing newline.
void keep_tail(const char *text, std::size_t length, char *out,
               std::size_t size) noexcept {
  std::size_t start = (length > (size - 1U)) ? (length - (size - 1U)) : 0U;
  if (start > 0U) {
    const void *newline = std::memchr(text + start, '\n', length - start);
    if (newline != nullptr) {
      start = static_cast<std::size_t>(static_cast<const char *>(newline) -
                                       text) +
              1U;
    }
  }
  std::size_t end = length;
  while ((end > start) && ((text[end - 1U] == '\n') ||
                           (text[end - 1U] == '\r') || (text[end - 1U] == ' '))) {
    --end;
  }
  std::memcpy(out, text + start, end - start);
  out[end - start] = '\0';
}

/// Logs how `job` finished.
void log_finished(const ReimportJob &job) noexcept {
  char line[kReimportPathBytes * 2U + kReimportMessageBytes] = {};
  if (job.state == ReimportState::Succeeded) {
    std::snprintf(line, sizeof(line), "reimported %s -> %s", job.source,
                  job.output);
    core::log_message(core::LogLevel::Info, kLogChannel, line);
    return;
  }
  std::snprintf(line, sizeof(line),
                "reimport of %s failed (exit %d); the previous output is "
                "kept: %s",
                job.source, job.exitCode, job.message);
  core::log_message(core::LogLevel::Error, kLogChannel, line);
}

} // namespace

std::expected<std::uint32_t, ReimportRefusal>
ReimportQueue::request(const char *sourcePath) noexcept {
  if ((sourcePath == nullptr) || (sourcePath[0] == '\0') ||
      (std::strlen(sourcePath) >= kReimportPathBytes) ||
      !core::os_file_exists(sourcePath)) {
    return std::unexpected(ReimportRefusal::NoSuchSource);
  }
  if (cooked_suffix(sourcePath) == nullptr) {
    return std::unexpected(ReimportRefusal::NotCookable);
  }
  char packer[kReimportPathBytes] = {};
  if (!locate_asset_packer(packer, sizeof(packer))) {
    return std::unexpected(ReimportRefusal::NoPacker);
  }
  for (const ReimportJob &job : jobs_) {
    if ((job.id != 0U) && (job.state == ReimportState::Queued) &&
        (std::strcmp(job.source, sourcePath) == 0)) {
      return job.id;
    }
  }
  ReimportJob *slot = free_slot();
  if (slot == nullptr) {
    return std::unexpected(ReimportRefusal::QueueFull);
  }
  *slot = ReimportJob{};
  slot->id = nextId_;
  nextId_ = (nextId_ == UINT32_MAX) ? 1U : (nextId_ + 1U);
  std::memcpy(slot->source, sourcePath, std::strlen(sourcePath) + 1U);
  return slot->id;
}

ReimportJob *ReimportQueue::free_slot() noexcept {
  ReimportJob *oldest = nullptr;
  for (ReimportJob &job : jobs_) {
    if (job.id == 0U) {
      return &job;
    }
    const bool finished = (job.state == ReimportState::Succeeded) ||
                          (job.state == ReimportState::Failed);
    if (finished && ((oldest == nullptr) || (job.id < oldest->id))) {
      oldest = &job;
    }
  }
  return oldest;
}

bool ReimportQueue::update(std::uint64_t nowNs) noexcept {
  bool finished = false;
  if (running_ < kReimportJobCapacity) {
    if (child_.poll() == core::ProcessState::Running) {
      if ((nowNs - runningSinceNs_) < kReimportTimeoutNs) {
        return false;
      }
      child_.kill();
      finish_running(true);
    } else {
      finish_running(false);
    }
    finished = true;
  }
  start_next(nowNs);
  return finished;
}

void ReimportQueue::start_next(std::uint64_t nowNs) noexcept {
  ReimportJob *next = nullptr;
  for (ReimportJob &job : jobs_) {
    if ((job.id != 0U) && (job.state == ReimportState::Queued) &&
        ((next == nullptr) || (job.id < next->id))) {
      next = &job;
    }
  }
  if (next == nullptr) {
    return;
  }
  char packer[kReimportPathBytes] = {};
  const bool located = locate_asset_packer(packer, sizeof(packer));
  const bool placed =
      runtime::editor_primary_output_os_path(next->source, next->output,
                                             sizeof(next->output)) ||
      default_output(next->source, cooked_suffix(next->source), next->output,
                     sizeof(next->output));
  const char *const argv[] = {packer, next->source, next->output, nullptr};
  core::ProcessSpec spec{};
  spec.argv = argv;
  spec.standardOutput = core::ProcessStream::Capture;
  spec.standardError = core::ProcessStream::Capture;
  if (!located || !placed || !child_.start(spec)) {
    next->state = ReimportState::Failed;
    std::snprintf(next->message, sizeof(next->message), "%s",
                  !located  ? "no asset packer to run"
                  : !placed ? "no output path fits for this source"
                            : "the asset packer could not start");
    log_finished(*next);
    return;
  }
  next->state = ReimportState::Running;
  running_ = static_cast<std::size_t>(next - jobs_);
  runningSinceNs_ = nowNs;
}

void ReimportQueue::finish_running(bool ended) noexcept {
  ReimportJob &job = jobs_[running_];
  running_ = kReimportJobCapacity;
  job.exitCode = child_.exit_code();
  if (ended) {
    std::snprintf(job.message, sizeof(job.message),
                  "the cook ran past %llu seconds and was ended",
                  static_cast<unsigned long long>(kReimportTimeoutNs /
                                                  1000000000ULL));
  } else {
    keep_tail(child_.output(), child_.output_size(), job.message,
              sizeof(job.message));
  }
  job.state = (!ended && (job.exitCode == 0)) ? ReimportState::Succeeded
                                               : ReimportState::Failed;
  log_finished(job);
  if (job.state == ReimportState::Succeeded) {
    // A source cooked for the first time is referable at once. A refusal
    // or identity conflict is logged by path; the cook itself succeeded.
    static_cast<void>(runtime::editor_catalog_cook(job.output));
  }
}

void ReimportQueue::finish(std::uint64_t timeoutNs) noexcept {
  if (running_ < kReimportJobCapacity) {
    const std::uint64_t start = core::platform_ticks_ns();
    bool ended = false;
    while (child_.poll() == core::ProcessState::Running) {
      if ((core::platform_ticks_ns() - start) >= timeoutNs) {
        child_.kill();
        ended = true;
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    finish_running(ended);
  }
  for (ReimportJob &job : jobs_) {
    job = ReimportJob{};
  }
}

const ReimportJob *ReimportQueue::find(std::uint32_t id) const noexcept {
  for (const ReimportJob &job : jobs_) {
    if ((id != 0U) && (job.id == id)) {
      return &job;
    }
  }
  return nullptr;
}

const ReimportJob *
ReimportQueue::latest_for(const char *sourcePath) const noexcept {
  const ReimportJob *latest = nullptr;
  for (const ReimportJob &job : jobs_) {
    if ((job.id != 0U) && (sourcePath != nullptr) &&
        (std::strcmp(job.source, sourcePath) == 0) &&
        ((latest == nullptr) || (job.id > latest->id))) {
      latest = &job;
    }
  }
  return latest;
}

const char *reimport_refusal_text(ReimportRefusal refusal) noexcept {
  switch (refusal) {
  case ReimportRefusal::NoSuchSource:
    return "no source file at that path";
  case ReimportRefusal::NotCookable:
    return "the asset packer does not cook this type of source";
  case ReimportRefusal::QueueFull:
    return "every reimport job is still queued or running";
  case ReimportRefusal::NoPacker:
    return "no asset packer beside the editor, nor where ENGINE_ASSET_PACKER "
           "names one";
  }
  return "refused";
}

const char *reimport_state_name(ReimportState state) noexcept {
  switch (state) {
  case ReimportState::Queued:
    return "queued";
  case ReimportState::Running:
    return "running";
  case ReimportState::Succeeded:
    return "succeeded";
  case ReimportState::Failed:
    return "failed";
  }
  return "failed";
}

bool locate_asset_packer(char *out, std::size_t size) noexcept {
  if ((out == nullptr) || (size == 0U)) {
    return false;
  }
  if (core::non_empty_env("ENGINE_ASSET_PACKER", out, size)) {
    if (core::os_file_exists(out)) {
      return true;
    }
    out[0] = '\0';
    return false;
  }
  return core::find_app_content_file(kPackerName, out, size);
}

namespace {

constexpr core::ConsoleArg kReimportArgs[] = {
    {"path", core::ConsoleValueType::String, true,
     "The source's path in the project, such as assets/props/crate.gltf",
     false, 0.0, 0.0},
};

constexpr core::ConsoleCommandSpec kReimportSpec{
    "asset_reimport",
    "Cook a source asset again with the asset packer, in the background",
    kReimportArgs,
    1U,
    core::ConsoleValueType::Integer,
    "The job's id, for asset_reimport_status",
    false};

constexpr core::ConsoleArg kStatusArgs[] = {
    {"job", core::ConsoleValueType::Integer, true,
     "A job id asset_reimport returned", true, 1.0, 4294967295.0},
};

constexpr core::ConsoleCommandSpec kStatusSpec{
    "asset_reimport_status",
    "Report a reimport: its state, source, output, exit status and the "
    "asset packer's last output",
    kStatusArgs,
    1U,
    core::ConsoleValueType::String,
    "queued, running, succeeded or failed",
    false};

void reimport_command(const char *const *args, int, void *userData) noexcept {
  auto *queue = static_cast<ReimportQueue *>(userData);
  // An agent's path stays inside the project: relative, with no "." or
  // ".." segment, as a cook stamp's paths are.
  if (!content::cook_stamp_path_is_contained(args[1])) {
    core::console_fail("asset_reimport: the path must stay inside the "
                       "project");
    return;
  }
  const std::expected<std::uint32_t, ReimportRefusal> id =
      queue->request(args[1]);
  if (!id.has_value()) {
    char reason[256] = {};
    std::snprintf(reason, sizeof(reason), "asset_reimport: %s",
                  reimport_refusal_text(id.error()));
    core::console_fail(reason);
    return;
  }
  core::console_return_integer(static_cast<std::int64_t>(*id));
}

void status_command(const char *const *args, int, void *userData) noexcept {
  const auto *queue = static_cast<const ReimportQueue *>(userData);
  const ReimportJob *job = queue->find(
      static_cast<std::uint32_t>(std::strtoul(args[1], nullptr, 10)));
  if (job == nullptr) {
    char reason[128] = {};
    std::snprintf(reason, sizeof(reason),
                  "asset_reimport_status: no such job; the queue keeps the "
                  "last %zu",
                  kReimportJobCapacity);
    core::console_fail(reason);
    return;
  }
  char line[kReimportPathBytes + 32U] = {};
  std::snprintf(line, sizeof(line), "source: %s", job->source);
  core::console_print(line);
  if (job->output[0] != '\0') {
    std::snprintf(line, sizeof(line), "output: %s", job->output);
    core::console_print(line);
  }
  if (job->exitCode != -1) {
    std::snprintf(line, sizeof(line), "exit: %d", job->exitCode);
    core::console_print(line);
  }
  if (job->message[0] != '\0') {
    core::console_print(job->message);
  }
  core::console_return_string(reimport_state_name(job->state));
}

} // namespace

bool register_reimport_commands(ReimportQueue *queue) noexcept {
  if (queue == nullptr) {
    return false;
  }
  const bool reimport =
      core::console_register(kReimportSpec, &reimport_command, queue);
  const bool status =
      core::console_register(kStatusSpec, &status_command, queue);
  return reimport && status;
}

} // namespace engine::editor

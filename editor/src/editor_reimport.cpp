// Implements the editor's reimport queue and its console commands,
// declared in editor_reimport.h.

#include "editor_reimport.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <utility>

#include "editor_asset_index.h"
#include "editor_asset_packer.h"
#include "editor_cook_output.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/content_signature.h"
#include "engine/content/cook_contract.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/string_util.h"
#include "engine/core/vfs.h"
#include "engine/runtime/editor_asset_service.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.reimport";

/// The tools a cook of `sourcePath` runs, or the refusal naming the one
/// that is missing.
std::expected<PackerTools, ReimportRefusal>
find_cook_tools(const char *sourcePath) noexcept {
  PackerTools tools{};
  if (!find_packer_tools(&tools)) {
    return std::unexpected(ReimportRefusal::NoPacker);
  }
  if (cook_compiles_shaders(sourcePath) && !tools.can_compile_shaders()) {
    return std::unexpected(ReimportRefusal::NoShaderCompiler);
  }
  return tools;
}

/// Writes ReimportJob::asset for the source at `sourcePath`.
void write_job_asset(const char *sourcePath, char *out,
                     std::size_t size) noexcept {
  if (!asset_virtual_path(sourcePath, out, size)) {
    std::snprintf(out, size, "%s", sourcePath);
  }
}

/// The state of a file that a run for `job` writes whenever it makes anything:
/// a texture's picture, or the stamp of a cook.
std::uint64_t written_state(const ReimportJob &job) {
  return (job.purpose == ReimportPurpose::Picture)
             ? asset_picture_state(job.source)
             : content::file_signature(
                   (std::string(job.output) + content::kCookStampSuffix)
                       .c_str());
}

/// Puts in the message of `job` why the packer failed, from the `length`
/// bytes at `output` that it printed.
void tell_failure(ReimportJob &job, const char *output,
                  std::size_t length) noexcept {
  char printed[kReimportMessageBytes] = {};
  keep_output_tail(output, length, printed, sizeof(printed));
  // One that crashed says nothing.
  packer_failure_text((printed[0] != '\0')
                          ? printed
                          : "the asset packer stopped without saying why",
                      job.source, job.message, sizeof(job.message));
}

/// Logs that `job`, which nobody asked for by itself, did not work. A texture
/// without a picture still draws in the game, so that is a warning.
void log_import_failure(const ReimportJob &job) noexcept {
  const bool picture = job.purpose == ReimportPurpose::Picture;
  char line[kReimportPathBytes + kReimportMessageBytes + 64U] = {};
  std::snprintf(line, sizeof(line), "%s %s%s: %s",
                picture ? "no picture could be made of" : "could not import",
                job.asset,
                (job.purpose == ReimportPurpose::Update)
                    ? " again; the previous output is kept"
                    : "",
                job.message);
  core::log_message(picture ? core::LogLevel::Warning : core::LogLevel::Error,
                    kLogChannel, line);
}

/// Logs how `job` finished. An import that worked is counted where it was
/// asked for (editor_asset_imports.h), as a pack of a thousand would push
/// everything else out of the Log.
void log_finished(const ReimportJob &job) noexcept {
  if (job.purpose != ReimportPurpose::Reimport) {
    if (job.state == ReimportState::Failed) {
      log_import_failure(job);
    }
    return;
  }
  char line[kReimportPathBytes * 2U + kReimportMessageBytes + 64U] = {};
  if (job.state == ReimportState::Succeeded) {
    std::snprintf(line, sizeof(line),
                  job.madeFiles ? "reimported %s -> %s"
                                : "already up to date: %s -> %s",
                  job.source, job.output);
    core::log_message(core::LogLevel::Info, kLogChannel, line);
    return;
  }
  char exit[32] = {};
  if (job.exitCode != -1) {
    std::snprintf(exit, sizeof(exit), " (exit %d)", job.exitCode);
  }
  std::snprintf(line, sizeof(line),
                "reimport of %s failed%s; the previous output is kept: %s",
                job.source, exit, job.message);
  core::log_message(core::LogLevel::Error, kLogChannel, line);
}

} // namespace

bool is_reimportable(const char *sourcePath) noexcept {
  return cook_compiles_shaders(sourcePath) ||
         (cooked_output_suffix(sourcePath) != nullptr);
}

bool can_picture(const char *sourcePath) noexcept {
  if (content::classify_asset_path(sourcePath).tag !=
      content::AssetTypeTag::Texture) {
    return false;
  }
  const char *suffix = std::strrchr(sourcePath, '.');
  return (suffix != nullptr) && !core::equals_ignoring_case(suffix, ".dds") &&
         !core::equals_ignoring_case(suffix, ".ktx2");
}

std::expected<std::uint32_t, ReimportRefusal>
ReimportQueue::request(const char *sourcePath,
                       ReimportPurpose purpose) noexcept {
  if ((sourcePath == nullptr) || (sourcePath[0] == '\0') ||
      (std::strlen(sourcePath) >= kReimportPathBytes) ||
      !core::os_file_exists(sourcePath)) {
    return std::unexpected(ReimportRefusal::NoSuchSource);
  }
  if ((purpose == ReimportPurpose::Picture) ? !can_picture(sourcePath)
                                            : !is_reimportable(sourcePath)) {
    return std::unexpected(ReimportRefusal::NotCookable);
  }
  const std::expected<PackerTools, ReimportRefusal> tools =
      find_cook_tools(sourcePath);
  if (!tools.has_value()) {
    return std::unexpected(tools.error());
  }
  char asset[kReimportPathBytes] = {};
  write_job_asset(sourcePath, asset, sizeof(asset));
  for (const ReimportJob &job : jobs_) {
    if ((job.id != 0U) && (job.state == ReimportState::Queued) &&
        (std::strcmp(job.asset, asset) == 0)) {
      return job.id;
    }
  }
  ReimportJob *slot = free_slot();
  if (slot == nullptr) {
    return std::unexpected(ReimportRefusal::QueueFull);
  }
  *slot = ReimportJob{};
  slot->id = nextId_;
  slot->purpose = purpose;
  nextId_ = (nextId_ == UINT32_MAX) ? 1U : (nextId_ + 1U);
  std::memcpy(slot->source, sourcePath, std::strlen(sourcePath) + 1U);
  std::memcpy(slot->asset, asset, sizeof(asset));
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
  }
  start_next(nowNs);
  return std::exchange(unreported_, false);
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
  if (!start(*next)) {
    next->state = ReimportState::Failed;
    log_finished(*next);
    return;
  }
  next->state = ReimportState::Running;
  running_ = static_cast<std::size_t>(next - jobs_);
  runningSinceNs_ = nowNs;
}

bool ReimportQueue::start(ReimportJob &job) noexcept {
  const std::expected<PackerTools, ReimportRefusal> tools =
      find_cook_tools(job.source);
  if (!tools.has_value()) {
    std::snprintf(job.message, sizeof(job.message), "%s",
                  reimport_refusal_text(tools.error()));
    return false;
  }
  const bool picture = job.purpose == ReimportPurpose::Picture;
  if (!picture && !cook_output_path(job.source, job.output, sizeof(job.output),
                                    job.message, sizeof(job.message))) {
    return false;
  }
  writtenBefore_ = written_state(job);
  // The packer puts a texture's picture beside the output it is given, and a
  // texture is its own. A cook looks into its outputs too, so one that a
  // checkout or a sync brought from another cook is made again.
  const PackerCommand command =
      picture ? PackerCommand(*tools, {job.source, job.source})
              : PackerCommand(*tools, {job.source, job.output, "--verify"});
  if (!child_.start(command.process())) {
    std::snprintf(job.message, sizeof(job.message),
                  "the asset packer could not start");
    return false;
  }
  return true;
}

void ReimportQueue::finish_running(bool ended) noexcept {
  ReimportJob &job = jobs_[running_];
  running_ = kReimportJobCapacity;
  job.exitCode = child_.exit_code();
  job.state = (!ended && (job.exitCode == 0)) ? ReimportState::Succeeded
                                              : ReimportState::Failed;
  if (ended) {
    std::snprintf(job.message, sizeof(job.message),
                  "the cook ran past %llu seconds and was ended",
                  static_cast<unsigned long long>(kReimportTimeoutNs /
                                                  1000000000ULL));
  } else if (job.state == ReimportState::Failed) {
    tell_failure(job, child_.output(), child_.output_size());
  } else {
    job.madeFiles = written_state(job) != writtenBefore_;
    keep_output_tail(child_.output(), child_.output_size(), job.message,
                     sizeof(job.message));
  }
  log_finished(job);
  if (job.state == ReimportState::Succeeded) {
    log_packer_warnings(child_.output(), child_.output_size(), kLogChannel);
    if ((job.purpose != ReimportPurpose::Picture) &&
        (job.madeFiles || (job.purpose != ReimportPurpose::Update))) {
      take_in(job.output);
    }
  }
  unreported_ = true;
}

void ReimportQueue::take_in(const char *output) noexcept {
  if (takeIn_ != nullptr) {
    takeIn_(output);
    return;
  }
  // A refusal or an identity conflict is logged by path; the cook itself
  // succeeded.
  static_cast<void>(runtime::editor_catalog_cook(output, nullptr, nullptr));
}

void ReimportQueue::take_in_with(
    void (*takeIn)(const char *output) noexcept) noexcept {
  takeIn_ = takeIn;
}

void ReimportQueue::settle(std::uint64_t timeoutNs) noexcept {
  if (running_ == kReimportJobCapacity) {
    return;
  }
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

void ReimportQueue::follow_move(const runtime::AssetMove &move) noexcept {
  for (ReimportJob &job : jobs_) {
    char asset[kReimportPathBytes] = {};
    char source[kReimportPathBytes] = {};
    if ((job.id == 0U) || (job.state != ReimportState::Queued) ||
        !runtime::editor_moved_asset_path(move, job.asset, asset,
                                          sizeof(asset)) ||
        !core::vfs_resolve_os_path(asset, source, sizeof(source))) {
      continue;
    }
    std::memcpy(job.asset, asset, sizeof(asset));
    std::memcpy(job.source, source, sizeof(source));
  }
}

void ReimportQueue::finish(std::uint64_t timeoutNs) noexcept {
  settle(timeoutNs);
  for (ReimportJob &job : jobs_) {
    job = ReimportJob{};
  }
  unreported_ = false;
}

bool ReimportQueue::idle() const noexcept {
  for (const ReimportJob &job : jobs_) {
    if ((job.id != 0U) && ((job.state == ReimportState::Queued) ||
                           (job.state == ReimportState::Running))) {
      return false;
    }
  }
  return true;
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
  if (sourcePath == nullptr) {
    return nullptr;
  }
  char asset[kReimportPathBytes] = {};
  write_job_asset(sourcePath, asset, sizeof(asset));
  const ReimportJob *latest = nullptr;
  for (const ReimportJob &job : jobs_) {
    if ((job.id != 0U) && (std::strcmp(job.asset, asset) == 0) &&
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
    return kNoPackerText;
  case ReimportRefusal::NoShaderCompiler:
    return kNoShaderCompilerText;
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
  char source[kReimportPathBytes] = {};
  if (!agent_asset_os_path(args[1], source, sizeof(source))) {
    core::console_fail("asset_reimport: the path must stay inside the "
                       "project");
    return;
  }
  const std::expected<std::uint32_t, ReimportRefusal> id =
      queue->request(source);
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

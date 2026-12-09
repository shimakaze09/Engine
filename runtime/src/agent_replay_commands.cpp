// Implements the console commands an agent records and replays a held
// run's play with, over runtime/play_recording.h: record writes the
// steps' input and World::state_hash checkpoints, and replay feeds the
// input back and compares each checkpoint, so an agent learns not only
// that a change altered the outcome but the first tick and hash section
// where it did. Both start at tick 0 of a held session -- where a fresh
// run with the same scene begins -- because a recording's ticks are its
// session's.

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/runtime/play_recording.h"
#include "engine/runtime/sim_control.h"

#include <cstdio>
#include <cstring>

namespace engine::runtime {

namespace {

constexpr core::ConsoleArg kPathArgs[] = {
    {"path", core::ConsoleValueType::String, true,
     "The recording's manifest: a relative path ending in .demo, its input "
     "log beside it as .input",
     false, 0.0, 0.0},
};

constexpr core::ConsoleCommandSpec kRecordSpec{
    "record",
    "Record this held run's steps and state hashes from tick 0",
    kPathArgs,
    1U,
    core::ConsoleValueType::Boolean,
    "True once recording",
    false};
constexpr core::ConsoleCommandSpec kReplaySpec{
    "replay",
    "Replay a recording into this held run from tick 0, checking each hash",
    kPathArgs,
    1U,
    core::ConsoleValueType::Boolean,
    "True once replaying; step then runs the recording's input",
    false};
constexpr core::ConsoleCommandSpec kStopSpec{
    "record_stop",
    "Save the open recording, or end the open replay with its summary",
    nullptr,
    0U,
    core::ConsoleValueType::Boolean,
    "False only when a recording could not be saved",
    false};
constexpr core::ConsoleCommandSpec kReportSpec{
    "replay_report",
    "Say how the replay has gone: checkpoints compared, and where they "
    "first differed",
    nullptr,
    0U,
    core::ConsoleValueType::Boolean,
    "True when at least one checkpoint was compared and none differed",
    false};

/// Whether `path` stays under the working directory: relative, with no
/// ".." component.
bool path_stays_inside(const char *path) noexcept {
  if ((path[0] == '/') || (path[0] == '\\') ||
      ((path[0] != '\0') && (path[1] == ':'))) {
    return false;
  }
  for (const char *at = path; *at != '\0';) {
    const std::size_t length = std::strcspn(at, "/\\");
    if ((length == 2U) && (at[0] == '.') && (at[1] == '.')) {
      return false;
    }
    at += length;
    at += (*at != '\0') ? 1 : 0;
  }
  return true;
}

/// Refuses, with the reason, unless `path` is usable and the run is held
/// at tick 0 of its session with nothing recording or replaying.
bool ready_at_session_start(const char *command, const char *path) noexcept {
  const char *reason = nullptr;
  if (!path_stays_inside(path)) {
    reason = "the path must be relative, with no '..'";
  } else if ((simulated_world() == nullptr) || !simulation_in_session()) {
    reason = "no play session is running";
  } else if (!simulation_held() || (simulated_tick() != 0U)) {
    reason = "it starts at tick 0 of a held run, before any step";
  } else if (play_recording_active() || play_replay_active()) {
    reason = "a recording or replay is already open";
  }
  if (reason != nullptr) {
    char text[160] = {};
    std::snprintf(text, sizeof(text), "%s refused: %s", command, reason);
    core::console_fail(text);
    return false;
  }
  return true;
}

void cmd_record(const char *const *args, int, void *) noexcept {
  if (!ready_at_session_start("record", args[1])) {
    return;
  }
  if (!begin_play_recording(args[1])) {
    core::console_fail("record refused; the log says why");
    return;
  }
  core::console_return_boolean(true);
}

void cmd_replay(const char *const *args, int, void *) noexcept {
  if (!ready_at_session_start("replay", args[1])) {
    return;
  }
  if (!begin_play_replay(args[1])) {
    core::console_fail("replay refused; the log says why");
    return;
  }
  core::console_return_boolean(true);
}

void cmd_stop(const char *const *, int, void *) noexcept {
  const bool saved = end_play_log();
  if (!saved) {
    core::console_fail("the recording could not be saved; the log says why");
    return;
  }
  core::console_return_boolean(true);
}

void cmd_report(const char *const *, int, void *) noexcept {
  const PlayReplayReport report = play_replay_report();
  char text[192] = {};
  std::snprintf(text, sizeof(text),
                "%llu of %llu checkpoints compared, %llu differ",
                static_cast<unsigned long long>(report.compared),
                static_cast<unsigned long long>(report.recorded),
                static_cast<unsigned long long>(report.mismatched));
  core::console_print(text);
  if (report.firstDivergentSection != PlayHashSection::None) {
    std::snprintf(text, sizeof(text), "first difference: tick %llu, %s",
                  static_cast<unsigned long long>(report.firstDivergentTick),
                  play_hash_section_name(report.firstDivergentSection));
    core::console_print(text);
  }
  core::console_return_boolean((report.compared > 0U) &&
                               (report.mismatched == 0U));
}

} // namespace

void register_agent_replay_commands() noexcept {
  static_cast<void>(core::console_register(kRecordSpec, &cmd_record, nullptr));
  static_cast<void>(core::console_register(kReplaySpec, &cmd_replay, nullptr));
  static_cast<void>(core::console_register(kStopSpec, &cmd_stop, nullptr));
  static_cast<void>(core::console_register(kReportSpec, &cmd_report, nullptr));
}

} // namespace engine::runtime

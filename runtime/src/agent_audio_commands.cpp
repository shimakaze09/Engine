// Implements audio_source, the console command an agent plays, stops,
// pauses and resumes an entity's authored AudioSource with, and reads its
// state from (decision 0027), through the run's bound AudioSources as a
// script's engine.play_audio_source does.

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/runtime/audio_sources.h"
#include "engine/runtime/world.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace engine::runtime {

namespace {

constexpr core::ConsoleArg kSourceArgs[] = {
    {"id", core::ConsoleValueType::Integer, true,
     "The entity's persistent id, as entities lists it", true, 1.0,
     4294967295.0},
    {"action", core::ConsoleValueType::String, false,
     "play, stop, pause, resume, or status (the default) to change nothing",
     false, 0.0, 0.0},
};

constexpr core::ConsoleCommandSpec kSourceSpec{
    "audio_source",
    "Play, stop, pause or resume an entity's Audio Source, or read it",
    kSourceArgs,
    2U,
    core::ConsoleValueType::String,
    "Its state after the action: playing, paused or stopped",
    false};

/// Reads `action` as a command into `out`, or as status into `isStatus`;
/// false for a word it does not know.
bool parse_action(const char *action, AudioSourceCommand *out,
                  bool *isStatus) noexcept {
  constexpr const char *kNames[] = {"play", "stop", "pause", "resume"};
  static_assert(std::size(kNames) == math::kAudioSourceCommandCount,
                "one console word per AudioSourceCommand");
  *isStatus = (std::strcmp(action, "status") == 0);
  for (std::uint32_t index = 0U; index < std::size(kNames); ++index) {
    if (std::strcmp(action, kNames[index]) == 0) {
      *out = static_cast<AudioSourceCommand>(index);
      return true;
    }
  }
  return *isStatus;
}

void cmd_audio_source(const char *const *args, int argCount, void *) noexcept {
  const World *world = agent_world_or_fail("audio_source");
  const Entity entity =
      (world != nullptr) ? agent_entity_or_fail(*world, "audio_source", args[1])
                         : kInvalidEntity;
  AudioSources *sources = bound_audio_sources();
  if (entity == kInvalidEntity) {
    return;
  }
  if ((sources == nullptr) || !world->has_audio_source(entity)) {
    core::console_fail("audio_source: the entity has no Audio Source");
    return;
  }
  const char *action = (argCount > 2) ? args[2] : "status";
  AudioSourceCommand command = AudioSourceCommand::Play;
  bool isStatus = false;
  if (!parse_action(action, &command, &isStatus)) {
    char text[96] = {};
    std::snprintf(text, sizeof(text), "audio_source: unknown action %s",
                  action);
    core::console_fail(text);
    return;
  }
  if (!isStatus && !sources->command(*world, entity, command)) {
    core::console_fail("audio_source: every source slot is in use");
    return;
  }
  core::console_return_string(sources->paused(entity)    ? "paused"
                              : sources->playing(entity) ? "playing"
                                                         : "stopped");
}

} // namespace

void register_agent_audio_commands() noexcept {
  static_cast<void>(
      core::console_register(kSourceSpec, &cmd_audio_source, nullptr));
}

} // namespace engine::runtime

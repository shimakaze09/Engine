// Implements particle_emitter, the console command an agent plays, stops
// and clears an entity's authored Particle Emitter with and counts its
// particles by (decision 0027), on the run's own ParticleEmitters as a
// script's engine.play_particle_emitter does.

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/runtime/particle_emitters.h"
#include "engine/runtime/world.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace engine::runtime {

namespace {

constexpr core::ConsoleArg kEmitterArgs[] = {
    {"id", core::ConsoleValueType::Integer, true,
     "The entity's persistent id, as entities lists it", true, 1.0,
     4294967295.0},
    {"action", core::ConsoleValueType::String, false,
     "play, stop, clear, or status (the default) to change nothing", false,
     0.0, 0.0},
};

constexpr core::ConsoleCommandSpec kEmitterSpec{
    "particle_emitter",
    "Play, stop or clear an entity's Particle Emitter, or count its "
    "particles",
    kEmitterArgs,
    2U,
    core::ConsoleValueType::Integer,
    "Its living particles as of the last fixed step; play takes effect at "
    "the next",
    false};

/// Reads `action` as a command into `out`, or as status into `isStatus`;
/// false for a word it does not know.
bool parse_action(const char *action, ParticleEmitterCommand *out,
                  bool *isStatus) noexcept {
  constexpr const char *kNames[] = {"play", "stop", "clear"};
  static_assert(std::size(kNames) == math::kParticleEmitterCommandCount,
                "one console word per ParticleEmitterCommand");
  *isStatus = (std::strcmp(action, "status") == 0);
  for (std::uint32_t index = 0U; index < std::size(kNames); ++index) {
    if (std::strcmp(action, kNames[index]) == 0) {
      *out = static_cast<ParticleEmitterCommand>(index);
      return true;
    }
  }
  return *isStatus;
}

void cmd_particle_emitter(const char *const *args, int argCount,
                          void *userData) noexcept {
  auto *emitters = static_cast<ParticleEmitters *>(userData);
  const World *world = agent_world_or_fail("particle_emitter");
  const Entity entity =
      (world != nullptr)
          ? agent_entity_or_fail(*world, "particle_emitter", args[1])
          : kInvalidEntity;
  if (entity == kInvalidEntity) {
    return;
  }
  if (!world->has_particle_emitter(entity)) {
    core::console_fail("particle_emitter: the entity has no Particle Emitter");
    return;
  }
  const char *action = (argCount > 2) ? args[2] : "status";
  ParticleEmitterCommand command = ParticleEmitterCommand::Play;
  bool isStatus = false;
  if (!parse_action(action, &command, &isStatus)) {
    char text[96] = {};
    std::snprintf(text, sizeof(text), "particle_emitter: unknown action %s",
                  action);
    core::console_fail(text);
    return;
  }
  if (!isStatus && !emitters->command(*world, entity, command)) {
    core::console_fail("particle_emitter: every emitter slot is in use");
    return;
  }
  const ParticlePool *pool = emitters->pool_of(entity);
  core::console_return_integer(
      (pool != nullptr) ? static_cast<std::int64_t>(pool->alive_count()) : 0);
}

} // namespace

bool register_agent_particle_commands(ParticleEmitters &emitters) noexcept {
  return core::console_register_replacing(kEmitterSpec, &cmd_particle_emitter,
                                          &emitters);
}

void unregister_agent_particle_commands(ParticleEmitters &emitters) noexcept {
  static_cast<void>(core::console_unregister(kEmitterSpec.name, &emitters));
}

} // namespace engine::runtime

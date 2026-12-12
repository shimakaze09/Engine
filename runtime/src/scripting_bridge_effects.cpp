// Implements the effects half of the scripting bridge
// (scripting_bridge_effects.h): Particle Emitter commands and counts on the
// ParticleEmitters the table was made for.

#include "scripting_bridge_effects.h"

#include "engine/runtime/particle_emitters.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

namespace {

bool scripting_command_particle_emitter(
    void *emitters, World *world, Entity entity,
    ParticleEmitterCommand command) noexcept {
  return (emitters != nullptr) && (world != nullptr) &&
         static_cast<ParticleEmitters *>(emitters)->command(*world, entity,
                                                            command);
}

std::uint32_t scripting_particle_emitter_count(const void *emitters,
                                               Entity entity) noexcept {
  const ParticlePool *pool =
      (emitters != nullptr)
          ? static_cast<const ParticleEmitters *>(emitters)->pool_of(entity)
          : nullptr;
  return (pool != nullptr) ? pool->alive_count() : 0U;
}

} // namespace

scripting::EffectsServices
make_scripting_effects_services(ParticleEmitters *emitters) noexcept {
  scripting::EffectsServices s{};
  s.particleEmitters = emitters;
  s.command_particle_emitter_op = &scripting_command_particle_emitter;
  s.particle_emitter_count_op = &scripting_particle_emitter_count;
  return s;
}

} // namespace engine::runtime

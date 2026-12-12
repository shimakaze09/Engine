// Implements World's accessors for its effect components: the particle
// emitter, an authored reference to a Particle System asset whose
// particles the frame pipeline simulates (particle_emitters.h).

#include "engine/runtime/world.h"

#include "world_component_access.h"

namespace engine::runtime {

bool World::add_particle_emitter(
    Entity entity, const ParticleEmitterComponent &component) noexcept {
  return static_cast<bool>(add_component_checked(
      m_particleEmitters, entity, component, "add_particle_emitter"));
}

bool World::remove_particle_emitter(Entity entity) noexcept {
  return remove_component_checked(m_particleEmitters, entity,
                                  "remove_particle_emitter");
}

bool World::has_particle_emitter(Entity entity) const noexcept {
  return is_valid_entity(entity) && m_particleEmitters.contains(entity);
}

bool World::get_particle_emitter(
    Entity entity, ParticleEmitterComponent *outComponent) const noexcept {
  return get_component_checked(m_particleEmitters, entity, outComponent,
                               "get_particle_emitter");
}

} // namespace engine::runtime

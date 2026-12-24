// Implements World's accessors for its effect components: the particle
// emitter, an authored reference to a Particle System asset whose
// particles the frame pipeline simulates (particle_emitters.h), and the
// materials of a mesh's sections past the first.

#include "engine/runtime/world.h"

#include "world_component_access.h"

namespace engine::runtime {

bool World::add_particle_emitter(
    Entity entity, const ParticleEmitterComponent &component) noexcept {
  return add_component_checked(m_particleEmitters, entity, component,
                               "add_particle_emitter");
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

bool World::add_material_slots(
    Entity entity, const MaterialSlotsComponent &component) noexcept {
  return add_component_checked(m_materialSlots, entity, component,
                               "add_material_slots");
}

bool World::remove_material_slots(Entity entity) noexcept {
  return remove_component_checked(m_materialSlots, entity,
                                  "remove_material_slots");
}

bool World::get_material_slots(
    Entity entity, MaterialSlotsComponent *outComponent) const noexcept {
  return get_component_checked(m_materialSlots, entity, outComponent,
                               "get_material_slots");
}

MaterialSlotsComponent *World::get_material_slots_ptr(Entity entity) noexcept {
  return get_component_ptr_checked(m_materialSlots, entity);
}

const MaterialSlotsComponent *
World::get_material_slots_ptr(Entity entity) const noexcept {
  return get_component_ptr_checked(m_materialSlots, entity);
}

} // namespace engine::runtime

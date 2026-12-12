// Declares the effects half of the scripting bridge: the EffectsServices
// table scripting's effects bindings call, on a run's Particle Emitters.

#pragma once

#include "engine/scripting/services/effects_services.h"

namespace engine::runtime {

class ParticleEmitters;

/// Every EffectsServices operation, acting on `emitters`, which the caller
/// owns and keeps alive while the table is bound. Null makes every
/// operation refuse.
scripting::EffectsServices
make_scripting_effects_services(ParticleEmitters *emitters) noexcept;

} // namespace engine::runtime

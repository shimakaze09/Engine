// The visual-effects operations scripting's effects bindings call: the
// authored Particle Emitters of the running World.

#pragma once

#include "engine/scripting/services/service_types.h"

namespace engine::scripting {

/// Effects operations the runtime provides to scripting; null until bound.
struct EffectsServices {
  /// The run's particle emitters, handed back to each operation below. It
  /// belongs to the run that filled this table, which keeps it alive while
  /// the table is bound; null when the run has none, and each operation
  /// then refuses. Opaque to scripting.
  void *particleEmitters = nullptr;
  /// Plays, stops or clears the entity's Particle Emitter
  /// (runtime::ParticleEmitters::command); false, changing nothing, when
  /// it has none or no run is playing. Allocates nothing.
  bool (*command_particle_emitter_op)(
      void *emitters, runtime::World *world, runtime::Entity entity,
      runtime::ParticleEmitterCommand command) noexcept = nullptr;
  /// How many of the entity's particles are alive as of the last fixed
  /// step; 0 when it has no started emitter.
  std::uint32_t (*particle_emitter_count_op)(
      const void *emitters, runtime::Entity entity) noexcept = nullptr;
};

} // namespace engine::scripting

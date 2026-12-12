// Declares the runtime side of the scripting bridge: building the service
// tables scripting declares (one RuntimeServices) for a run, and installing
// them and the World into scripting's service locators.

#pragma once

#include "engine/scripting/runtime_services.h"

namespace engine::runtime {

class ParticleEmitters;

/// The service tables scripting reaches the runtime through, with the
/// effects operations acting on `particleEmitters`; null makes them refuse.
/// The caller owns the emitters and keeps them alive while the tables are
/// bound. Allocates nothing.
scripting::RuntimeServices
scripting_runtime_services(ParticleEmitters *particleEmitters) noexcept;

/// Binds `world` and `services` into scripting and into `locator`.
/// `services` is referenced, not copied: it must outlive the binding.
void bind_scripting_runtime(World *world, core::ServiceLocator &locator,
                            const scripting::RuntimeServices &services) noexcept;
/// As above with tables whose effects operations act on no Particle
/// Emitters, for a host that steps none.
void bind_scripting_runtime(World *world,
                            core::ServiceLocator &locator) noexcept;
/// Clears scripting runtime bindings from an explicit service locator.
void unbind_scripting_runtime(core::ServiceLocator &locator) noexcept;

} // namespace engine::runtime

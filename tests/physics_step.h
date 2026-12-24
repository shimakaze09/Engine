// Integrates a test's World by one fixed step, for the suites that drive the
// physics phase by phase to see one of them alone. The pipeline runs the
// same integration as one job per chunk of bodies, and
// engine_integration_thread_count_determinism holds that the chunks change
// nothing.

#pragma once

#include "engine/runtime/physics_bridge.h"
#include "engine/runtime/world.h"

namespace engine::tests {

/// Integrates every rigid body of `world`, which must be in Simulation, by
/// `deltaSeconds` seconds; false when the step is refused.
inline bool step_physics(engine::runtime::World &world,
                         float deltaSeconds) noexcept {
  return engine::runtime::step_physics_range(world, 0U, world.transform_count(),
                                             deltaSeconds);
}

} // namespace engine::tests

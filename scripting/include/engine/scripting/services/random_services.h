// The gameplay random stream scripting's random bindings draw from,
// kept in the World so a run is reproducible from its state.

#pragma once

#include "engine/scripting/services/service_types.h"

namespace engine::scripting {

/// Random-stream operations the runtime provides to scripting; null
/// until bound.
struct RandomServices {
  // The gameplay random stream, drawn through the World so a script's
  // randomness is part of the simulation state a run is reproducible
  // from. Three operations rather than exposing the stream itself: the
  // scripting side holds no simulation state of its own, so there is one
  // place a reset has to reach rather than two to keep in step.
  double (*random_double)(runtime::World *world) noexcept = nullptr;
  std::int64_t (*random_range)(runtime::World *world, std::int64_t minimum,
                               std::int64_t maximum) noexcept = nullptr;
  void (*seed_random)(runtime::World *world,
                      std::uint64_t seed) noexcept = nullptr;
};

} // namespace engine::scripting

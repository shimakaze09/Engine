// Declares how an authored surface becomes a drawable shading program:
// the render backend claims it a program id past the presets and loads
// the fragment variants the asset packer cooked beside it, paired with
// the shared forward vertex stage.

#pragma once

#include "engine/renderer/material.h"

#include <cstdint>

namespace engine::renderer {

/// The program id the authored surface `surface` (its content::AssetId)
/// draws through in the live render backend, claimed and loaded from the
/// cooked variants beside `surfacePath` (a VFS path) the first time it is
/// asked for and the same id on every later call, which also loads a
/// program that did not load once a cook of it has finished since. Each
/// time a cook it has not seen is loaded, the parameters that cook
/// declares are registered for the id (program_parameters.h). The ids
/// hold for the backend's lifetime, which is the engine run's. {0, false}
/// with no live backend or no free id (logged once). Main thread;
/// allocates only in the shader system's load of the program.
AcquiredProgram acquire_authored_program(std::uint64_t surface,
                                         const char *surfacePath) noexcept;

} // namespace engine::renderer

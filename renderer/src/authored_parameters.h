// Declares how the renderer registers an authored surface's parameters:
// the surface cook records them in its index beside the binaries
// (surface.sh's ENGINE_PARAM_* lines), and the program id the surface is
// claimed under declares them, so a material's values reach the surface
// as they reach a preset.

#pragma once

#include <cstdint>

#include "engine/renderer/program_parameters.h"

namespace engine::renderer {

/// Registers in `store`, for `programId`, the parameters the cook's index
/// of the surface at `surfacePath` (a VFS path) records, in place of any
/// the id declared before: none when the index names none. False, logged
/// as a Warning naming the surface, when the index cannot be read, is not
/// the document the cook writes, or holds a declaration the store
/// refuses; the id is then left with no parameters, so nothing binds
/// against a declaration that no longer matches its binaries, and the
/// surface's uniforms read as zero. Main thread; allocates only to read
/// the index.
bool register_authored_parameters(ProgramParameterStore &store,
                                  std::uint8_t programId,
                                  const char *surfacePath) noexcept;

} // namespace engine::renderer

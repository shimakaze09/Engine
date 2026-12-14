// Answers acquire_authored_program from the live backend: the forward
// path row owns the program table an authored surface registers into, so
// this finds that row and hands the request on, then registers the
// parameters a newly loaded cook declares.

#include "engine/renderer/authored_programs.h"

#include "authored_parameters.h"
#include "command_buffer_context.h"
#include "forward_programs.h"

namespace engine::renderer {

AcquiredProgram acquire_authored_program(std::uint64_t surface,
                                         const char *surfacePath) noexcept {
  BackendState &backend = backend_state();
  if (!backend.initialized || backend.failed) {
    return AcquiredProgram{};
  }
  ForwardPrograms *programs = engine_forward_programs(backend);
  if (programs == nullptr) {
    return AcquiredProgram{};
  }
  bool newCook = false;
  const AcquiredProgram acquired = acquire_authored_shading_program(
      *programs, surface, surfacePath, &newCook);
  // The id's declarations are its cook's: registered with the program it
  // loaded, and again whenever a new cook replaces it.
  if (newCook) {
    static_cast<void>(register_authored_parameters(
        program_parameter_store(), acquired.programId, surfacePath));
  }
  return acquired;
}

} // namespace engine::renderer

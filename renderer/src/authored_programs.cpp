// Answers acquire_authored_program from the live backend: the forward
// path row owns the program table an authored surface registers into, so
// this only finds that row and hands the request on.

#include "engine/renderer/authored_programs.h"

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
  return acquire_authored_shading_program(*programs, surface, surfacePath);
}

} // namespace engine::renderer

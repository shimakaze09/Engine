// Implements the child-process backend (platform_process_backend.h) over
// SDL's process API, which spawns with posix_spawnp and no shell on POSIX
// and starts nothing on the web. Windows has its own backend, since SDL
// cannot start a console child without a console window there and still
// report its exit code.

#include "platform_process_backend.h"

#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_stdinc.h>

namespace engine::core::process_backend {

namespace {

SDL_ProcessIO sdl_stream(ProcessStream stream) noexcept {
  switch (stream) {
  case ProcessStream::Discard:
    return SDL_PROCESS_STDIO_NULL;
  case ProcessStream::Capture:
    return SDL_PROCESS_STDIO_APP;
  case ProcessStream::Inherit:
    break;
  }
  return SDL_PROCESS_STDIO_INHERITED;
}

/// Sets `props` to run `spec` under `environment`.
bool describe(SDL_PropertiesID props, const ProcessSpec &spec,
              SDL_Environment *environment) noexcept {
  const bool merged = (spec.standardOutput == ProcessStream::Capture) &&
                      (spec.standardError == ProcessStream::Capture);
  // SDL reads the vector and copies what it keeps before returning.
  bool ok = SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER,
                                   const_cast<char **>(spec.argv)) &&
            SDL_SetPointerProperty(props,
                                   SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER,
                                   environment) &&
            SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,
                                  SDL_PROCESS_STDIO_NULL) &&
            SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,
                                  sdl_stream(spec.standardOutput));
  if (merged) {
    return ok && SDL_SetBooleanProperty(
                     props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN,
                     true);
  }
  return ok && SDL_SetNumberProperty(props,
                                     SDL_PROP_PROCESS_CREATE_STDERR_NUMBER,
                                     sdl_stream(spec.standardError));
}

/// The stream the child's captured output arrives on, if any.
SDL_IOStream *captured_stream(SDL_Process *process) noexcept {
  const SDL_PropertiesID props = SDL_GetProcessProperties(process);
  void *out =
      SDL_GetPointerProperty(props, SDL_PROP_PROCESS_STDOUT_POINTER, nullptr);
  if (out == nullptr) {
    out = SDL_GetPointerProperty(props, SDL_PROP_PROCESS_STDERR_POINTER,
                                 nullptr);
  }
  return static_cast<SDL_IOStream *>(out);
}

} // namespace

void *spawn(const ProcessSpec &spec) noexcept {
  // The child inherits the environment as it is now: SDL's default is a
  // copy taken the first time it was asked for, which misses a variable
  // this process set since, as a native spawn would not.
  SDL_Environment *environment = SDL_CreateEnvironment(true);
  const SDL_PropertiesID props = SDL_CreateProperties();
  SDL_Process *process = nullptr;
  if ((environment != nullptr) && (props != 0U) &&
      describe(props, spec, environment)) {
    process = SDL_CreateProcessWithProperties(props);
  }
  SDL_DestroyProperties(props);
  SDL_DestroyEnvironment(environment);
  return process;
}

std::size_t read(void *child, char *out, std::size_t capacity) noexcept {
  SDL_IOStream *stream = captured_stream(static_cast<SDL_Process *>(child));
  return (stream != nullptr) ? SDL_ReadIO(stream, out, capacity) : 0U;
}

bool reap(void *child, bool block, int *exitCode) noexcept {
  return SDL_WaitProcess(static_cast<SDL_Process *>(child), block, exitCode);
}

void terminate(void *child) noexcept {
  static_cast<void>(SDL_KillProcess(static_cast<SDL_Process *>(child), true));
}

void release(void *child) noexcept {
  SDL_DestroyProcess(static_cast<SDL_Process *>(child));
}

} // namespace engine::core::process_backend

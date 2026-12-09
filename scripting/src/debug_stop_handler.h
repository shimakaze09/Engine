// How the Lua debug hook hands a stop (a breakpoint or a finished step) to
// whatever debugger front end is attached, and which step that front end
// asks for next. The debug adapter (DAP) server installs itself here, so
// the hook below it never calls up into the server.

#pragma once

#include <cstdint>

struct lua_State;

namespace engine::scripting {

/// The step a debugger asks for after a stop.
enum class DebugStepMode : std::uint8_t {
  Continue,
  Next,
  StepIn,
  StepOut,
};

/// A debugger front end, as the debug hook sees it. Both are null when
/// none is installed.
struct DebugStopHandler final {
  /// True while a client is attached and stops should go to it.
  bool (*active)() noexcept = nullptr;
  /// Reports a stop at `source`:`line` for `reason` and blocks until the
  /// client resumes; returns the step it asked for.
  DebugStepMode (*onStopped)(lua_State *state, const char *source, int line,
                             const char *reason) noexcept = nullptr;
};

/// Installs `handler` as the front end stops go to, or with a
/// default-constructed handler removes it. Main thread only.
void set_debug_stop_handler(const DebugStopHandler &handler) noexcept;

} // namespace engine::scripting

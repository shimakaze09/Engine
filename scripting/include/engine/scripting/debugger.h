// The Lua debugger's breakpoint table, which the debug adapter (DAP)
// transport fills.

#pragma once

namespace engine::scripting {

/// Clears every breakpoint (used by the DAP transport).
void debugger_clear_breakpoints() noexcept;
/// Clears only one source file's breakpoints (DAP per-source replace).
void debugger_clear_breakpoints_for_source(const char *file) noexcept;
/// Adds a DAP breakpoint; false when the breakpoint table is full.
bool debugger_add_breakpoint(const char *file, int line) noexcept;

} // namespace engine::scripting

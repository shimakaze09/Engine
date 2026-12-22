// The Lua debugger's breakpoint table, which the debug adapter (DAP)
// transport fills.

#pragma once

namespace engine::scripting {

/// Clears every breakpoint (used by the DAP transport).
void debugger_clear_breakpoints() noexcept;
/// Clears only one source file's breakpoints (DAP per-source replace).
void debugger_clear_breakpoints_for_source(const char *file) noexcept;
/// Adds a breakpoint on `line`, counted from 1, of the script `file` names:
/// by the end of its path in the project, or by its whole path on disk.
/// False when the table is full, or `file` is empty or too long to hold.
bool debugger_add_breakpoint(const char *file, int line) noexcept;

} // namespace engine::scripting

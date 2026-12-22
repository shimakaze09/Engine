// A script's file: where the path a script is asked for lies on disk, and
// the Lua chunk its text becomes. The chunk is named by the path asked
// for, so an error, a traceback, print and the debugger name a script as
// the project does, whatever folder the project is in.

#pragma once

#include <cstddef>

struct lua_State;

namespace engine::scripting {

/// Holds any script's path on disk, terminator included.
inline constexpr std::size_t kMaxScriptOsPath = 1024U;

/// Resolves a script path to the OS path its chunk is read from: through
/// the VFS mount when the path's prefix is mounted, so scripts load from
/// the configured asset root rather than from wherever the process was
/// launched; a path under no mount keeps its cwd-relative spelling,
/// which is what tests and tooling that write scripts beside the binary
/// rely on. False when the resolved path does not fit outCapacity.
bool resolve_script_os_path(const char *path, char *out,
                            std::size_t outCapacity) noexcept;

/// Whether the script at `path` is the file at `osPath`, as another program
/// spells it: '\' reads as '/' and an ASCII letter's case does not count,
/// as on Windows. Two files told apart by case alone match alike; such a
/// pair already breaks a project on Windows.
bool script_is_file(const char *path, const char *osPath) noexcept;

/// Loads the script at `osPath` as a chunk named by `path`, and leaves it
/// on the stack. Text only: Lua's undumper trusts its input, so a file
/// that begins with the bytecode signature is a load error, never a chunk.
/// Raises Lua's error when the file cannot be read or does not parse, so it
/// is called inside a protected call.
void load_script_chunk(lua_State *state, const char *path,
                       const char *osPath) noexcept;

} // namespace engine::scripting

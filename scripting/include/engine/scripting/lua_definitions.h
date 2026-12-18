// Declares the Lua Language Server definitions of the scripting API: a
// "---@meta" file, read by VS Code's Lua extension or any editor that runs
// the language server, which gives scripts autocompletion, hover text and
// type errors against the engine's API, as a C# author's IDE gives them.
// The file is written from the running VM and the World's reflection, never
// by hand: every engine.* function the VM registers with the signature its
// registration declares (or fun(...): any where it declares none), every
// service namespace, every reflected component as a class of its fields,
// the vec2, vec3 and quat values, and engine.get_property typed for each
// property the project's scripts declare.

#pragma once

#include <span>

namespace engine::scripting {

/// Writes the definitions to `path`, a staged write that replaces the file
/// only when the whole of it is written. `scripts` are paths of the
/// project's scripts, read as entity scripts are (through the VFS, else as
/// given) and scanned without running them; engine.get_property gets an
/// overload per property they declare, in their order. Needs scripting
/// initialized and, for the component classes, the runtime bound; without
/// a runtime the file holds no component classes. False, with the reason
/// logged and any previous file left as it was, when the VM is not
/// running, a script cannot be read, the definitions outgrow their buffer,
/// or the write fails. Main thread; cold, it allocates its buffers.
bool write_lua_definitions(const char *path,
                           std::span<const char *const> scripts = {}) noexcept;

} // namespace engine::scripting

// Declares the Lua Language Server definitions of the scripting API: a
// "---@meta" file, read by VS Code's Lua extension or any editor that runs
// the language server, which gives scripts autocompletion, hover text and
// type errors against the engine's API, as a C# author's IDE gives them.
// The file is written from the running VM and the World's reflection, never
// by hand: every engine.* function the VM registers with the signature its
// registration declares (or fun(...): any where it declares none), every
// service namespace, every reflected component as a class of its fields,
// and the vec2, vec3 and quat values.

#pragma once

namespace engine::scripting {

/// Writes the definitions to `path`, a staged write that replaces the file
/// only when the whole of it is written. Needs scripting initialized and,
/// for the component classes, the runtime bound; without a runtime the
/// file holds no component classes. False, with the reason logged and any
/// previous file left as it was, when the VM is not running, the
/// definitions outgrow their buffer, or the write fails. Main thread; cold,
/// it allocates one buffer.
bool write_lua_definitions(const char *path) noexcept;

} // namespace engine::scripting

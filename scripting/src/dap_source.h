// How the debug server and its client name a script to each other. A
// client knows files by their path on disk and the debugger knows a script
// by its chunk's name, its path in the project, so every name crosses here.

#pragma once

#include <cstddef>

namespace engine::core {
class JsonParser;
class JsonWriter;
struct JsonValue;
} // namespace engine::core

namespace engine::scripting {

/// Reads the path of the `source` a request's `args` name into `out`. A
/// path that does not fit whole is refused, with a logged warning, since a
/// cut one names another file. False, with `out` empty, when the request
/// gives none that can be read.
bool read_client_source(const core::JsonParser &parser,
                        const core::JsonValue &args, char *out,
                        std::size_t capacity) noexcept;

/// Writes a stack frame's `source` for the chunk named `chunkName`: the
/// path on disk of the script it was loaded from, for the client to open.
/// A chunk made of no file keeps the name Lua gives it.
void write_client_source(core::JsonWriter &writer,
                         const char *chunkName) noexcept;

} // namespace engine::scripting

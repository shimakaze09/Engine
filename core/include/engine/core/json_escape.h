// Escapes text for the inside of a JSON string. This is the one escaping
// rule shared by JsonWriter's documents and the JSON log format. It depends
// on nothing, so the logger can use it without a cycle through json.cpp,
// which itself logs.

#pragma once

#include <cstddef>

namespace engine::core {

/// Receives one run of escaped bytes from json_escape. Returns false to
/// stop the escape, for example when the destination is full.
using JsonEscapeSink = bool (*)(const char *bytes, std::size_t size,
                                void *user) noexcept;

/// Writes `value` (null-terminated, treated as UTF-8 and passed through
/// byte for byte; null is the empty string) to `sink` as the body of a
/// JSON string, without the surrounding quotes.
/// - '"' and '\\' are escaped with a backslash.
/// - '\n', '\r' and '\t' use their short escapes.
/// - Every other byte below 0x20 becomes \u00XX.
/// Returns false as soon as `sink` does, and true once the whole value has
/// been written. Allocates nothing and may run on any thread.
bool json_escape(const char *value, JsonEscapeSink sink, void *user) noexcept;

} // namespace engine::core

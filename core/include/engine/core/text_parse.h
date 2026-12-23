// Parses whole text tokens into numbers and booleans, strictly: the parsers
// a cvar value, a stored preference and a console argument share, so each
// reads a token as the others do, within the width it asks for.
#pragma once

#include <cstdint>

namespace engine::core {

/// Parses `text` as one finite float: the whole token, with no leading
/// space, no trailing text, no overflow and no inf or nan spelling. False,
/// with `*out` unchanged, for anything else, a null or empty `text`
/// included.
bool parse_float_token(const char *text, float *out) noexcept;

/// Parses `text` as exactly "1" or "true" (true), or "0" or "false"
/// (false). False, with `*out` unchanged, for anything else.
bool parse_bool_token(const char *text, bool *out) noexcept;

/// Parses `text` as one base-10 int: the whole token, no trailing text,
/// no overflow. False, with `*out` unchanged, for anything else.
bool parse_int_token(const char *text, int *out) noexcept;

/// parse_int_token for a 64-bit integer.
bool parse_int64_token(const char *text, std::int64_t *out) noexcept;

} // namespace engine::core

// Parses whole text tokens into numbers and booleans, strictly: the one parser a cvar
// value, a stored preference and a console argument share, so a value one
// of them accepts the others accept too.
#pragma once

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

} // namespace engine::core

// Implements the strict whole-token parsers in text_parse.h.

#include "engine/core/text_parse.h"

#include <cctype>
#include <charconv>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace engine::core {

namespace {

/// parse_int_token for any width of integer.
template <typename Integer>
bool parse_integer_token(const char *text, Integer *out) noexcept {
  if ((text == nullptr) || (out == nullptr)) {
    return false;
  }
  const char *end = text + std::strlen(text);
  Integer parsed = 0;
  const auto result = std::from_chars(text, end, parsed, 10);
  if ((result.ec != std::errc{}) || (result.ptr != end) || (text == end)) {
    return false;
  }
  *out = parsed;
  return true;
}

} // namespace

bool parse_float_token(const char *text, float *out) noexcept {
  if ((text == nullptr) || (out == nullptr) || (text[0] == '\0') ||
      (std::isspace(static_cast<unsigned char>(text[0])) != 0)) {
    return false;
  }
  // strtof rather than std::from_chars: AppleClang's libc++ still deletes
  // the floating-point overload. The checks restore from_chars's
  // strictness.
  errno = 0;
  char *end = nullptr;
  const float parsed = std::strtof(text, &end);
  if ((end != text + std::strlen(text)) || (errno == ERANGE) ||
      !std::isfinite(parsed)) {
    return false;
  }
  *out = parsed;
  return true;
}

bool parse_bool_token(const char *text, bool *out) noexcept {
  if ((text == nullptr) || (out == nullptr)) {
    return false;
  }
  if ((std::strcmp(text, "1") == 0) || (std::strcmp(text, "true") == 0)) {
    *out = true;
    return true;
  }
  if ((std::strcmp(text, "0") == 0) || (std::strcmp(text, "false") == 0)) {
    *out = false;
    return true;
  }
  return false;
}

bool parse_int_token(const char *text, int *out) noexcept {
  return parse_integer_token(text, out);
}

bool parse_int64_token(const char *text, std::int64_t *out) noexcept {
  return parse_integer_token(text, out);
}

} // namespace engine::core

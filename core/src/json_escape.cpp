// Implements json_escape: hands unescaped runs to the sink whole, and
// writes each byte that needs it as its own escape sequence.

#include "engine/core/json_escape.h"

namespace engine::core {

namespace {

/// The escape for `ch`, or nullptr when it is written as itself. Bytes
/// below 0x20 without a short form use `scratch`.
const char *escape_for(unsigned char ch, char (&scratch)[7]) noexcept {
  switch (ch) {
  case '"':
    return "\\\"";
  case '\\':
    return "\\\\";
  case '\n':
    return "\\n";
  case '\r':
    return "\\r";
  case '\t':
    return "\\t";
  default:
    break;
  }
  if (ch >= 0x20U) {
    return nullptr;
  }
  constexpr char kHex[] = "0123456789ABCDEF";
  scratch[0] = '\\';
  scratch[1] = 'u';
  scratch[2] = '0';
  scratch[3] = '0';
  scratch[4] = kHex[(ch >> 4U) & 0x0FU];
  scratch[5] = kHex[ch & 0x0FU];
  scratch[6] = '\0';
  return scratch;
}

/// Length of a short, null-terminated escape sequence.
std::size_t escape_length(const char *escape) noexcept {
  std::size_t length = 0U;
  while (escape[length] != '\0') {
    ++length;
  }
  return length;
}

} // namespace

bool json_escape(const char *value, JsonEscapeSink sink, void *user) noexcept {
  if ((value == nullptr) || (sink == nullptr)) {
    return sink != nullptr;
  }
  const char *run = value;
  for (const char *cursor = value; *cursor != '\0'; ++cursor) {
    char scratch[7] = {};
    const char *escape =
        escape_for(static_cast<unsigned char>(*cursor), scratch);
    if (escape == nullptr) {
      continue;
    }
    if ((cursor > run) &&
        !sink(run, static_cast<std::size_t>(cursor - run), user)) {
      return false;
    }
    if (!sink(escape, escape_length(escape), user)) {
      return false;
    }
    run = cursor + 1;
  }
  const char *end = run;
  while (*end != '\0') {
    ++end;
  }
  return (end == run) || sink(run, static_cast<std::size_t>(end - run), user);
}

} // namespace engine::core

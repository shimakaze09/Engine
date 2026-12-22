// Verifies how JsonParser hands over a string's text. A strict copy gives
// the decoded text whole or leaves its buffer empty, whatever was wrong, so
// a caller that goes on after a refusal never holds part of a name. The
// plain copy cuts and reports the whole length.

#include "engine/core/json.h"

#include <cstring>
#include <string>

#include "../test_harness.h"

namespace {

using engine::core::JsonParser;

constexpr std::size_t kCapacity = 8U;

/// What a strict copy of the one-element array `text` leaves in a buffer
/// that held other text before it, or "<copied>" and the text on success.
std::string strict_copy_of(const char *text) {
  JsonParser parser{};
  engine::core::JsonValue value{};
  if (!parser.parse(text, std::strlen(text)) ||
      !parser.get_array_element(*parser.root(), 0U, &value)) {
    return "<does not parse>";
  }
  char out[kCapacity] = "before!";
  const bool copied = parser.copy_string_strict(value, out, sizeof(out));
  return copied ? std::string("<copied>") + out : std::string(out);
}

void check_strict_copy(engine::tests::TestContext &t) {
  t.check(strict_copy_of(R"(["1234567"])") == "<copied>1234567",
          "text that fits exactly is copied");
  t.check(strict_copy_of(R"(["a\"b\\c\u0021"])") == "<copied>a\"b\\c!",
          "its escapes are decoded");
  t.check(strict_copy_of(R"([""])") == "<copied>", "an empty text is copied");
  t.check(strict_copy_of(R"(["12345678"])").empty(),
          "one byte more than fits leaves nothing");
  t.check(strict_copy_of(R"(["ab\u0000cd"])").empty(),
          "nor does text that no C string can hold");
  t.check(strict_copy_of("[12]").empty(), "nor a value that is no string");
}

void check_plain_copy(engine::tests::TestContext &t) {
  JsonParser parser{};
  const char *text = R"(["12345\n789"])";
  engine::core::JsonValue value{};
  char out[kCapacity] = {};
  std::size_t length = 0U;
  t.check(parser.parse(text, std::strlen(text)) &&
              parser.get_array_element(*parser.root(), 0U, &value) &&
              parser.copy_string(value, out, sizeof(out), &length) &&
              (std::strcmp(out, "12345\n7") == 0) && (length == 9U),
          "a plain copy cuts, and reports the decoded length");

  const char *raw = nullptr;
  t.check(parser.as_string(value, &raw, &length) &&
              (std::string(raw, length) == R"(12345\n789)"),
          "as_string gives the text with its escapes still in it");
}

} // namespace

int main() {
  engine::tests::TestContext t;
  check_strict_copy(t);
  check_plain_copy(t);
  return t.finish("json_string_copy");
}

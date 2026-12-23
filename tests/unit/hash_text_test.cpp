// Pins the text a 64-bit hash or id is recorded as in the files a cook writes
// (core::hex_u64, core::parse_hex_u64): 16 lowercase hex digits, since every
// cook stamp and cooked document on a disk has one; read back in either
// letter case, and refused for any other length or character, with what the
// caller had left as it was.

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>

#include "../test_harness.h"
#include "engine/core/hash.h"

namespace {

using engine::core::hex_u64;
using engine::core::parse_hex_u64;

engine::tests::TestContext g_tests{};

struct Spelled final {
  std::uint64_t value;
  const char *text;
};

constexpr Spelled kSpelled[] = {
    {0U, "0000000000000000"},
    {1U, "0000000000000001"},
    {0x0123456789abcdefULL, "0123456789abcdef"},
    {0xf000000000000000ULL, "f000000000000000"},
    {std::numeric_limits<std::uint64_t>::max(), "ffffffffffffffff"},
};

void check_spelling() {
  for (const Spelled &spelled : kSpelled) {
    std::uint64_t value = ~spelled.value;
    g_tests.check(std::strcmp(hex_u64(spelled.value).text, spelled.text) == 0,
                  "a value has one spelling, leading zeros included");
    g_tests.check(parse_hex_u64(spelled.text, 16U, &value) &&
                      (value == spelled.value),
                  "which reads back as it");
  }
  std::uint64_t value = 0U;
  g_tests.check(parse_hex_u64("0123456789ABCDEF", 16U, &value) &&
                    (value == 0x0123456789abcdefULL),
                "upper case letters read the same");
  g_tests.check(parse_hex_u64("00000000000000ff coin.mesh", 16U, &value) &&
                    (value == 0xffU),
                "and the digits a line starts with, by their count");
}

void check_refusals() {
  std::uint64_t value = 42U;
  bool refused = true;
  for (const char *text :
       {"", "0", "012345678abcdef", "00123456789abcdef", "0x23456789abcdef",
        "+123456789abcdef", "-123456789abcdef", " 123456789abcdef",
        "0123456789abcde ", "0123456789abcdeg", "0123456789abcde/",
        "0123456789abcde:", "0123456789abcde@", "0123456789abcde`"}) {
    refused = refused && !parse_hex_u64(text, std::strlen(text), &value);
  }
  g_tests.check(refused, "anything but 16 hex digits is refused");
  g_tests.check(!parse_hex_u64(nullptr, 16U, &value) &&
                    !parse_hex_u64("0123456789abcdef", 16U, nullptr),
                "and so is null");
  g_tests.check(value == 42U, "with the value as it was");
}

} // namespace

int main() {
  check_spelling();
  check_refusals();
  return g_tests.finish("hash text tests");
}

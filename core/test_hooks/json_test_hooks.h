// What the suites read of a JSON parser to hold it to its promises: how
// many elements its array walks parsed, and whether its scratch ran out.

#pragma once

#include <cstdint>

#include "engine/core/json.h"

namespace engine::core {

struct JsonParserTestAccess final {
  /// Elements parsed by get_array_element to reach requested indices since
  /// parse(); an ascending walk over N elements, nested walks included,
  /// costs O(N) of these.
  static std::uint64_t array_element_scans(const JsonParser &parser) noexcept {
    return parser.m_arrayElementScans.total();
  }
  /// True once a pointer-returning navigation call since parse() found the
  /// scratch ring full and returned nullptr.
  static bool scratch_exhausted(const JsonParser &parser) noexcept {
    return parser.m_scratchExhausted;
  }
};

} // namespace engine::core

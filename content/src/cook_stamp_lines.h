// Cuts the text of a cook stamp into its lines, and a line that is about one
// file into its parts, for what in this library reads stamps. What each kind of
// line says is in cook_contract.h.

#pragma once

#include <algorithm>
#include <cstddef>
#include <string_view>

#include "engine/core/hash.h"

namespace engine::content {

/// Cuts the next line off the front of `text`, its line end left out.
inline std::string_view take_stamp_line(std::string_view *text) noexcept {
  const std::size_t end = std::min(text->find('\n'), text->size());
  std::string_view line = text->substr(0U, end);
  text->remove_prefix(std::min(end + 1U, text->size()));
  if (line.ends_with('\r')) {
    line.remove_suffix(1U);
  }
  return line;
}

/// What a line "<key> <value> <path>" says of the file at `path`; both are
/// empty for any other line.
struct StampedFile final {
  std::string_view value{};
  /// Relative to the stamp.
  std::string_view path{};
};

/// Reads `line` as one with `key`, whose value has `valueLength` characters: a
/// hash or a local id, unless told otherwise. What they are is not looked at.
inline StampedFile
stamped_file(std::string_view line, std::string_view key,
             std::size_t valueLength = core::kHexU64Digits) noexcept {
  const std::size_t valueAt = key.size() + 1U;
  const std::size_t pathAt = valueAt + valueLength + 1U;
  if (!line.starts_with(key) || (line.size() <= pathAt) ||
      (line[valueAt - 1U] != ' ') || (line[pathAt - 1U] != ' ')) {
    return {};
  }
  return StampedFile{line.substr(valueAt, valueLength), line.substr(pathAt)};
}

} // namespace engine::content

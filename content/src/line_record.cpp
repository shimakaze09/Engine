// Implements the record of lines declared in line_record.h.

#include "engine/content/line_record.h"

#include <cstddef>
#include <cstdint>
#include <utility>

#include "engine/core/atomic_file.h"
#include "engine/core/file_read.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/core/text_parse.h"

namespace engine::content {
namespace {

/// Takes the next line off `rest`, without its end; nothing when no whole line
/// is left.
std::optional<std::string_view> take_line(std::string_view *rest) noexcept {
  const std::size_t end = rest->find('\n');
  if (end == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view line = rest->substr(0U, end);
  rest->remove_prefix(end + 1U);
  return line;
}

/// The number at the end of the first line of a record called `title`; -1 when
/// `line` is not that.
std::int64_t counted_lines(std::string_view line, std::string_view title) {
  std::int64_t count = -1;
  if (!line.starts_with(title) || (line.size() <= title.size()) ||
      (line[title.size()] != ' ') ||
      !core::parse_int64_token(
          std::string(line.substr(title.size() + 1U)).c_str(), &count)) {
    return -1;
  }
  return count;
}

} // namespace

std::optional<std::vector<std::string>>
read_line_record(const char *osPath, std::string_view title) {
  core::NothrowBuffer<char> bytes{};
  std::size_t size = 0U;
  const core::FileReadResult read =
      core::read_whole_file(osPath, &bytes, &size);
  if (read != core::FileReadResult::Ok) {
    return (read == core::FileReadResult::Absent)
               ? std::optional(std::vector<std::string>{})
               : std::nullopt;
  }
  std::string_view text(bytes.data(), size);
  const std::int64_t count =
      counted_lines(take_line(&text).value_or(std::string_view{}), title);
  std::vector<std::string> lines{};
  while (!text.empty()) {
    const std::optional<std::string_view> line = take_line(&text);
    if (!line.has_value()) {
      return std::nullopt;
    }
    lines.emplace_back(*line);
  }
  return ((count >= 0) && (static_cast<std::uint64_t>(count) == lines.size()))
             ? std::optional(std::move(lines))
             : std::nullopt;
}

bool write_line_record(const char *osPath, std::string_view title,
                       const std::vector<std::string> &lines) {
  std::string text(title);
  text.append(" ").append(std::to_string(lines.size())).append("\n");
  for (const std::string &line : lines) {
    text.append(line).append("\n");
  }
  return core::atomic_write_file(osPath, text.data(), text.size());
}

} // namespace engine::content

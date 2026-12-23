// Declares a record of lines, one fact each: a text file whose first line says
// what the record is of, in which version, and how many lines follow, so that
// one which is damaged or cut short is never taken for a whole one. It is for
// what one machine remembers of a project between sessions
// (core::project_data_dir) and can do without.

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::content {

/// The lines of the record at `osPath`, whose first line is `title`, a space
/// and their number. None when no file is there; nothing when it cannot be read
/// or is not one whole record of that title. Reads the disk and allocates: cold
/// path.
std::optional<std::vector<std::string>>
read_line_record(const char *osPath, std::string_view title);

/// Replaces the record at `osPath` atomically by one of `lines`, none of which
/// may hold a line break, in a folder that must exist. False when it could not
/// be written; the previous record stays then.
bool write_line_record(const char *osPath, std::string_view title,
                       const std::vector<std::string> &lines);

} // namespace engine::content

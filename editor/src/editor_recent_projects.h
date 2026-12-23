// The projects opened recently, kept per user, and what the project hub
// says of one: its name and initials, whether it is still there, when it
// was last opened, and the folder a new project goes in beside it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>

#include "editor_recent_list.h"

namespace engine::editor {

/// The projects opened recently, most recent first, kept per user with the
/// time each was opened.
RecentList &recent_projects() noexcept;

/// Writes the name a project is shown under: the .project document's stem,
/// or the directory's name for a directory. False, `out` emptied, when the
/// path names nothing or the name does not fit.
bool project_display_name(const char *path, char *out,
                          std::size_t capacity) noexcept;

/// Writes what stands for a project where there is no room for its name:
/// the first letter of each of its first two words, split at spaces, '_'
/// and '-', ASCII letters raised. `out` is emptied for a name with none or
/// a buffer they do not fit.
void project_initials(const char *name, char *out,
                      std::size_t capacity) noexcept;

/// Whether nothing is at the path of the recent project at `index`: it was
/// moved or deleted, or its drive is not connected. Looked for again only
/// when the list's entries change, since a path on a network drive that is
/// gone can stall each look. False past the end. Main thread.
bool recent_project_missing(std::size_t index) noexcept;

/// Writes how long before `now` the time `then` was: "Just now", "5
/// minutes ago", "3 hours ago", "2 days ago" up to a week, and then its
/// local date, as "4 Dec 2026". A `then` after `now`, which a clock set
/// back gives, reads as just now. `out` is emptied when `then` is 0, a
/// time that is not known.
void describe_time_since(std::time_t then, std::time_t now, char *out,
                         std::size_t capacity) noexcept;

/// Writes the folder a new project is suggested in: the one holding the
/// most recent project whose folder is there, so projects made one after
/// another land together, else the user's documents folder. The folder
/// `sample` is in, the directory of a sample that came with the editor
/// ("" for none), is passed over: it is the editor's own, and goes with it
/// when the editor is updated or removed. False, `out` emptied, with
/// neither.
bool suggest_project_location(const char *sample, char *out,
                              std::size_t capacity) noexcept;

/// Forgets what is cached of the list, which is read again on next use.
void recent_projects_reset() noexcept;

} // namespace engine::editor

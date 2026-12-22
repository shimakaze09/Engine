// Implements the recent projects and what the hub says of each, declared
// in editor_recent_projects.h.

#include "editor_recent_projects.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

#include "engine/content/project_document.h"
#include "engine/core/local_time.h"
#include "engine/core/platform.h"
#include "engine/core/string_util.h"
#include "engine/core/utf8.h"

namespace engine::editor {

namespace {

namespace fs = std::filesystem;

/// Kept whole: a project that is not found stays listed, marked, as Unity
/// Hub and Godot's project manager keep one, so a project on a drive that
/// is not connected comes back with it.
RecentList g_recentProjects{"editor_recent_projects.json",
                            "projects",
                            kMaxRecentEntries,
                            nullptr,
                            nullptr,
                            "opened"};

/// Which recent projects were not found, and the paths they were looked
/// for at.
struct MissingCache final {
  char checked[kMaxRecentEntries][kMaxRecentPathLength] = {};
  std::size_t count = 0U;
  bool valid = false;
  bool missing[kMaxRecentEntries] = {};
};

MissingCache g_missing{};

void refresh_missing(std::size_t count) noexcept {
  bool same = g_missing.valid && (g_missing.count == count);
  for (std::size_t i = 0U; same && (i < count); ++i) {
    same = std::strcmp(g_missing.checked[i],
                       recent_list_at(&g_recentProjects, i)) == 0;
  }
  if (same) {
    return;
  }
  g_missing.valid = true;
  g_missing.count = count;
  for (std::size_t i = 0U; i < count; ++i) {
    const char *path = recent_list_at(&g_recentProjects, i);
    std::snprintf(g_missing.checked[i], sizeof(g_missing.checked[i]), "%s",
                  path);
    g_missing.missing[i] = !recent_entry_exists(path);
  }
}

/// Whether `c` ends a word of a project's name.
bool ends_word(char c) noexcept {
  return (c == ' ') || (c == '_') || (c == '-');
}

/// The folder holding the project at `path`, its document or its directory.
fs::path folder_of_project(const char *path) noexcept {
  std::error_code ec{};
  fs::path project(path);
  if (!fs::is_directory(project, ec)) {
    project = project.parent_path();
  }
  return project.parent_path();
}

} // namespace

RecentList &recent_projects() noexcept { return g_recentProjects; }

bool project_display_name(const char *path, char *out,
                          std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  if ((path == nullptr) || (path[0] == '\0')) {
    return false;
  }
  fs::path parsed(path);
  while (!parsed.empty() && !parsed.has_filename()) {
    parsed = parsed.parent_path();
  }
  const std::string name =
      (parsed.extension() == content::kProjectFileExtension)
          ? parsed.stem().string()
          : parsed.filename().string();
  if (name.empty() || (name.size() >= capacity)) {
    return false;
  }
  std::memcpy(out, name.c_str(), name.size() + 1U);
  return true;
}

void project_initials(const char *name, char *out,
                      std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return;
  }
  out[0] = '\0';
  if (name == nullptr) {
    return;
  }
  constexpr int kLetters = 2;
  std::size_t length = 0U;
  const char *at = name;
  for (int letter = 0; letter < kLetters; ++letter) {
    while (ends_word(*at)) {
      ++at;
    }
    std::uint32_t codePoint = 0U;
    const std::size_t bytes = core::utf8_decode(at, &codePoint);
    if (bytes == 0U) {
      break;
    }
    if ((length + bytes) >= capacity) {
      out[0] = '\0';
      return;
    }
    std::memcpy(out + length, at, bytes);
    out[length] = core::ascii_upper(out[length]);
    length += bytes;
    while ((*at != '\0') && !ends_word(*at)) {
      ++at;
    }
  }
  out[length] = '\0';
}

bool recent_project_missing(std::size_t index) noexcept {
  const std::size_t count = recent_list_count(&g_recentProjects);
  if (index >= count) {
    return false;
  }
  refresh_missing(count);
  return g_missing.missing[index];
}

void describe_time_since(std::time_t then, std::time_t now, char *out,
                         std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return;
  }
  out[0] = '\0';
  if (then <= 0) {
    return;
  }
  constexpr long long kMinute = 60;
  constexpr long long kHour = 60 * kMinute;
  constexpr long long kDay = 24 * kHour;
  constexpr long long kWeek = 7 * kDay;
  const long long seconds = static_cast<long long>(now) - then;
  if (seconds < kMinute) {
    std::snprintf(out, capacity, "Just now");
    return;
  }
  if (seconds < kWeek) {
    const long long unit = (seconds < kHour)  ? kMinute
                           : (seconds < kDay) ? kHour
                                              : kDay;
    const char *name = (unit == kMinute) ? "minute"
                       : (unit == kHour) ? "hour"
                                         : "day";
    const long long count = seconds / unit;
    std::snprintf(out, capacity, "%lld %s%s ago", count, name,
                  (count == 1) ? "" : "s");
    return;
  }
  constexpr std::array kMonths{"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                               "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  const std::tm day = core::local_time(then);
  std::snprintf(out, capacity, "%d %s %d", day.tm_mday,
                kMonths[static_cast<std::size_t>(day.tm_mon) % kMonths.size()],
                day.tm_year + 1900);
}

bool suggest_project_location(const char *sample, char *out,
                              std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  const fs::path samples = fs::path(sample).parent_path();
  const std::size_t count = recent_list_count(&g_recentProjects);
  for (std::size_t i = 0U; i < count; ++i) {
    const fs::path folder =
        folder_of_project(recent_list_at(&g_recentProjects, i));
    std::error_code ec{};
    if (!fs::is_directory(folder, ec) ||
        (!samples.empty() && fs::equivalent(folder, samples, ec))) {
      continue;
    }
    const std::string text = folder.string();
    if (text.size() < capacity) {
      std::memcpy(out, text.c_str(), text.size() + 1U);
      return true;
    }
  }
  return core::platform_get_documents_dir(out, capacity);
}

void recent_projects_reset() noexcept {
  g_missing = MissingCache{};
  recent_list_forget(&g_recentProjects);
}

} // namespace engine::editor

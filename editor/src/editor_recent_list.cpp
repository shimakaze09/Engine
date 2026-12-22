// Implements the editor's recently-used lists: read once from the list's
// directory, most recent first, pruned of entries that no longer exist,
// and written back atomically after every change unless the stored file
// could not be read.

#include "editor_recent_list.h"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <system_error>

#include "engine/core/atomic_file.h"
#include "engine/core/file_read.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor";

/// Test-only override directory; empty means the per-user save directory.
char g_directoryOverride[900] = {};

std::size_t capacity_of(const RecentList &list) noexcept {
  return (list.capacity < kMaxRecentEntries) ? list.capacity
                                             : kMaxRecentEntries;
}

/// The directory `list` lives in: the test override when set, otherwise
/// the list's own directory, by default the per-user save directory.
bool resolve_directory(const RecentList &list, char *out,
                       std::size_t capacity) noexcept {
  if (g_directoryOverride[0] != '\0') {
    const int written = std::snprintf(out, capacity, "%s", g_directoryOverride);
    return (written > 0) && (static_cast<std::size_t>(written) < capacity);
  }
  if (list.directory != nullptr) {
    return list.directory(out, capacity);
  }
  return core::platform_get_save_dir(out, capacity);
}

bool build_path(const RecentList &list, char *out,
                std::size_t capacity) noexcept {
  char directory[900] = {};
  if (!resolve_directory(list, directory, sizeof(directory))) {
    return false;
  }
  const int written =
      std::snprintf(out, capacity, "%s/%s", directory, list.fileName);
  return (written > 0) && (static_cast<std::size_t>(written) < capacity);
}

/// Latches the list against writing back over a stored file this session
/// could not use, saying why once.
void refuse_stored_file(RecentList *list, const char *path,
                        const char *why) noexcept {
  list->loadFailed = true;
  char message[1200] = {};
  std::snprintf(message, sizeof(message),
                "recent list %s could not be used (%s); it starts empty and "
                "is not saved this session, so the stored file is kept",
                path, why);
  core::log_message(core::LogLevel::Warning, kLogChannel, message);
}

void persist(const RecentList &list) noexcept {
  // The stored list was never read this session, so the one in memory is
  // not a superset of it; writing would replace entries that may still be
  // good.
  if (list.loadFailed) {
    return;
  }
  char directory[900] = {};
  if (!resolve_directory(list, directory, sizeof(directory)) ||
      !core::create_directories_durably(directory)) {
    return;
  }
  char path[1024] = {};
  if (!build_path(list, path, sizeof(path))) {
    return;
  }

  core::JsonWriter writer{};
  writer.begin_object();
  writer.begin_array(list.arrayKey);
  for (std::size_t i = 0U; i < list.count; ++i) {
    writer.write_string_value(list.entries[i]);
  }
  writer.end_array();
  if (list.timesKey != nullptr) {
    writer.begin_array(list.timesKey);
    for (std::size_t i = 0U; i < list.count; ++i) {
      writer.write_uint64_value(static_cast<std::uint64_t>(list.times[i]));
    }
    writer.end_array();
  }
  writer.end_object();
  if (writer.failed()) {
    core::log_message(core::LogLevel::Error, kLogChannel,
                      "failed to serialize a recent list");
    return;
  }
  if (!core::atomic_write_file(path, writer.result(), writer.result_size())) {
    char message[1100] = {};
    std::snprintf(message, sizeof(message), "failed to write recent list %s",
                  path);
    core::log_message(core::LogLevel::Error, kLogChannel, message);
  }
}

/// Copies the entry at `from`, its path and its time, over the one at `to`.
void copy_entry(RecentList *list, std::size_t from, std::size_t to) noexcept {
  std::memcpy(list->entries[to], list->entries[from], kMaxRecentPathLength);
  list->times[to] = list->times[from];
}

/// Reads the stored list at `path` into `buffer`. False with none to read:
/// absent, as on a fresh profile, whose empty list saves normally, or not
/// readable, which is refused and so kept.
bool read_stored(RecentList *list, const char *path,
                 char (&buffer)[kMaxStoredRecentListBytes + 1U],
                 std::size_t *size) noexcept {
  const core::FileReadResult read =
      core::read_whole_file(path, buffer, sizeof(buffer), size);
  if (read == core::FileReadResult::Ok) {
    return true;
  }
  if (read != core::FileReadResult::Absent) {
    refuse_stored_file(list, path,
                       (read == core::FileReadResult::TooLarge)
                           ? "larger than any list this editor writes"
                           : "read fault");
  }
  return false;
}

/// Reads the stored times array into `times`, which the caller zeroed. An
/// absent array leaves them unknown; false for one that is not whole
/// numbers, one for each of the `stored` paths.
bool read_times(const core::JsonParser &parser, const core::JsonValue &root,
                const char *key, std::size_t stored,
                std::int64_t (&times)[kMaxRecentEntries]) noexcept {
  core::JsonValue array{};
  if ((key == nullptr) || !parser.get_object_field(root, key, &array)) {
    return true;
  }
  if ((array.type != core::JsonValue::Type::Array) ||
      (parser.array_size(array) != stored)) {
    return false;
  }
  for (std::size_t i = 0U; (i < stored) && (i < kMaxRecentEntries); ++i) {
    core::JsonValue element{};
    if (!parser.get_array_element(array, i, &element) ||
        !parser.as_int64(element, &times[i]) || (times[i] < 0)) {
      return false;
    }
  }
  return true;
}

/// Fills `list` from its stored `entries` and their `times`, up to its
/// capacity. False when an entry was left out: one that is not a path this
/// editor stores, or that is moved or deleted in a list that offers only
/// what still exists.
bool take_entries(RecentList *list, const core::JsonParser &parser,
                  const core::JsonValue &entries,
                  const std::int64_t (&times)[kMaxRecentEntries]) noexcept {
  const std::size_t stored = parser.array_size(entries);
  const std::size_t capacity = capacity_of(*list);
  bool whole = true;
  for (std::size_t i = 0U; (i < stored) && (list->count < capacity); ++i) {
    core::JsonValue element{};
    char entry[kMaxRecentPathLength] = {};
    if (!parser.get_array_element(entries, i, &element) ||
        !parser.copy_string(element, entry, sizeof(entry)) ||
        (entry[0] == '\0') ||
        ((list->stillExists != nullptr) && !list->stillExists(entry))) {
      whole = false;
      continue;
    }
    std::memcpy(list->entries[list->count], entry, sizeof(entry));
    list->times[list->count] = (i < kMaxRecentEntries) ? times[i] : 0;
    ++list->count;
  }
  return whole;
}

/// Where `path` is in `list`; its count when it is not there.
std::size_t position_of(const RecentList &list, const char *path) noexcept {
  std::size_t position = 0U;
  while ((position < list.count) &&
         (std::strcmp(list.entries[position], path) != 0)) {
    ++position;
  }
  return position;
}

} // namespace

bool recent_entry_is_file(const char *path) noexcept {
  std::error_code ec{};
  return std::filesystem::is_regular_file(path, ec) && !ec;
}

bool recent_entry_exists(const char *path) noexcept {
  std::error_code ec{};
  return std::filesystem::exists(path, ec) && !ec;
}

void recent_list_load_once(RecentList *list) noexcept {
  if ((list == nullptr) || list->loaded) {
    return;
  }
  list->loaded = true;
  list->count = 0U;
  list->loadFailed = false;

  char path[1024] = {};
  static char buffer[kMaxStoredRecentListBytes + 1U] = {};
  std::size_t size = 0U;
  if (!build_path(*list, path, sizeof(path)) ||
      !read_stored(list, path, buffer, &size)) {
    return;
  }

  core::JsonParser parser{};
  core::JsonValue entries{};
  core::JsonReadTracker readTracker{};
  std::int64_t times[kMaxRecentEntries] = {};
  const core::JsonValue *root =
      parser.parse(buffer, size) ? parser.root() : nullptr;
  if ((root != nullptr) && readTracker.reset_for(buffer, size)) {
    parser.set_read_tracker(&readTracker);
  }
  if ((root == nullptr) || (root->type != core::JsonValue::Type::Object) ||
      !parser.get_object_field(*root, list->arrayKey, &entries) ||
      (entries.type != core::JsonValue::Type::Array) ||
      !read_times(parser, *root, list->timesKey, parser.array_size(entries),
                  times)) {
    refuse_stored_file(list, path, "not a recent list");
    return;
  }

  // The list is rewritten from what was read, so a key this build does
  // not read is named before the next save drops it.
  static_cast<void>(
      core::json_log_unread_members(*root, readTracker, "editor", path,
                                    "the next change to the list drops it"));
  if (!take_entries(list, parser, entries, times)) {
    persist(*list);
  }
}

void recent_list_add(RecentList *list, const char *path) noexcept {
  if ((list == nullptr) || (path == nullptr) || (path[0] == '\0')) {
    return;
  }
  const std::size_t length = std::strlen(path);
  if ((length >= kMaxRecentPathLength) || (capacity_of(*list) == 0U)) {
    return;
  }
  recent_list_load_once(list);
  // The entries after the new front, oldest dropped past capacity: shift
  // down over the old copy of `path` (or the last kept entry).
  std::size_t end = position_of(*list, path);
  if ((end == list->count) && (list->count == capacity_of(*list))) {
    end = list->count - 1U;
  } else if (end == list->count) {
    ++list->count;
  }
  for (std::size_t i = end; i > 0U; --i) {
    copy_entry(list, i - 1U, i);
  }
  std::memcpy(list->entries[0], path, length + 1U);
  list->times[0] = static_cast<std::int64_t>(std::time(nullptr));
  persist(*list);
}

void recent_list_remove(RecentList *list, const char *path) noexcept {
  if ((list == nullptr) || (path == nullptr)) {
    return;
  }
  recent_list_load_once(list);
  std::size_t kept = 0U;
  for (std::size_t i = 0U; i < list->count; ++i) {
    if (std::strcmp(list->entries[i], path) == 0) {
      continue;
    }
    if (kept != i) {
      copy_entry(list, i, kept);
    }
    ++kept;
  }
  if (kept != list->count) {
    list->count = kept;
    persist(*list);
  }
}

void recent_list_rename(RecentList *list, const char *from,
                        const char *to) noexcept {
  if ((list == nullptr) || (from == nullptr) || (to == nullptr) ||
      (to[0] == '\0') || (std::strcmp(from, to) == 0)) {
    return;
  }
  const std::size_t length = std::strlen(to);
  recent_list_load_once(list);
  if ((length >= kMaxRecentPathLength) ||
      (position_of(*list, from) == list->count)) {
    return;
  }
  // An entry already at `to` is of a file that is gone from there.
  recent_list_remove(list, to);
  std::memcpy(list->entries[position_of(*list, from)], to, length + 1U);
  persist(*list);
}

std::size_t recent_list_count(RecentList *list) noexcept {
  recent_list_load_once(list);
  return (list != nullptr) ? list->count : 0U;
}

const char *recent_list_at(RecentList *list, std::size_t index) noexcept {
  recent_list_load_once(list);
  if ((list == nullptr) || (index >= list->count)) {
    return "";
  }
  return list->entries[index];
}

std::int64_t recent_list_time_at(RecentList *list, std::size_t index) noexcept {
  recent_list_load_once(list);
  if ((list == nullptr) || (list->timesKey == nullptr) ||
      (index >= list->count)) {
    return 0;
  }
  return list->times[index];
}

void recent_list_forget(RecentList *list) noexcept {
  if (list == nullptr) {
    return;
  }
  list->loaded = false;
  list->count = 0U;
  list->loadFailed = false;
}

void recent_lists_set_directory_override_for_tests(
    const char *directory) noexcept {
  std::snprintf(g_directoryOverride, sizeof(g_directoryOverride), "%s",
                (directory != nullptr) ? directory : "");
}

} // namespace engine::editor

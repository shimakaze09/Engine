// Implements the pipeline cache: the pipelines it holds, how one that is
// full makes room, and the file.
//
// The file holds, with every number as this machine stores it, since no
// other machine reads it:
//   FileHeader           whose pipelines and how many, and the hash of that
//                        and the records
//   FileRecord[count]    each one's id, and the hash and number of its bytes
//   the pipelines' bytes, one after another in the records' order
// The order is that of their use: those the run that wrote it used, then the
// rest as they stood before. What has gone unused for longest is therefore
// last, and no clock has to say so.

#include "pipeline_cache.h"

#include "engine/core/atomic_file.h"
#include "engine/core/file_read.h"
#include "engine/core/logging.h"
#include "engine/core/string_util.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <utility>

namespace engine::renderer {

namespace {

constexpr char kFileMagic[8] = {'E', 'N', 'G', 'P', 'I', 'P', 'E', 'S'};
/// Raised when FileHeader, FileRecord or the order they stand in changes.
constexpr std::uint32_t kFileLayout = 1U;

struct FileHeader final {
  char magic[8] = {};
  /// Of every byte from `layout` to the end of the records.
  std::uint64_t hash = 0U;
  std::uint32_t layout = kFileLayout;
  std::uint32_t count = 0U;
  PipelineCacheOwner owner{};
};

struct FileRecord final {
  std::uint64_t id = 0U;
  std::uint64_t hash = 0U;
  std::uint32_t size = 0U;
  std::uint32_t reserved = 0U;
};

// Written and compared as bytes, so neither may hold any padding.
static_assert(std::has_unique_object_representations_v<FileHeader>);
static_assert(std::has_unique_object_representations_v<FileRecord>);

std::uint64_t bytes_hash(const void *data, std::size_t size) noexcept {
  return core::bytes_fingerprint(data, size).hash;
}

/// The hash a header carries, of a file's `size` bytes up to the end of its
/// records.
std::uint64_t index_hash(const char *data, std::size_t size) noexcept {
  constexpr std::size_t kFrom = offsetof(FileHeader, layout);
  return bytes_hash(data + kFrom, size - kFrom);
}

enum class FileState : std::uint8_t {
  Usable,
  Absent,
  Unreadable,
  Damaged,
  OfAnother,
};

/// The records and the pipelines' bytes in a file's, which must outlive it.
struct FileView final {
  const char *records = nullptr;
  const char *bytes = nullptr;
  std::uint32_t count = 0U;

  FileRecord at(std::uint32_t index) const noexcept {
    FileRecord record{};
    std::memcpy(&record, records + (index * sizeof(FileRecord)),
                sizeof(record));
    return record;
  }
};

/// Whether the `size` bytes at `data` are a whole file of `owner`'s
/// pipelines, which `out` then shows. The pipelines' own bytes are left for
/// PipelineCache::read to check, one at a time.
FileState check_file(const char *data, std::size_t size,
                     const PipelineCacheOwner &owner, FileView *out) noexcept {
  FileHeader header{};
  if (size < sizeof(header)) {
    return FileState::Damaged;
  }
  std::memcpy(&header, data, sizeof(header));
  if (std::memcmp(header.magic, kFileMagic, sizeof(kFileMagic)) != 0) {
    return FileState::Damaged;
  }
  if (header.layout != kFileLayout) {
    return FileState::OfAnother;
  }
  const std::size_t room = (size - sizeof(header)) / sizeof(FileRecord);
  if (header.count > room) {
    return FileState::Damaged;
  }
  const std::size_t indexBytes =
      sizeof(header) + (header.count * sizeof(FileRecord));
  if (index_hash(data, indexBytes) != header.hash) {
    return FileState::Damaged;
  }
  if (std::memcmp(&header.owner, &owner, sizeof(owner)) != 0) {
    return FileState::OfAnother;
  }
  const FileView view{data + sizeof(header), data + indexBytes, header.count};
  std::uint64_t held = 0U;
  for (std::uint32_t i = 0U; i < view.count; ++i) {
    held += view.at(i).size;
  }
  if (held != size - indexBytes) {
    return FileState::Damaged;
  }
  *out = view;
  return FileState::Usable;
}

/// Reads the file at `path` into `text`, which `out` shows the pipelines of
/// when they are `owner`'s.
FileState read_file(const char *path, const PipelineCacheOwner &owner,
                    core::NothrowBuffer<char> *text, FileView *out) noexcept {
  std::size_t size = 0U;
  switch (core::read_whole_file(path, text, &size)) {
  case core::FileReadResult::Ok:
    return check_file(text->data(), size, owner, out);
  case core::FileReadResult::Absent:
    return FileState::Absent;
  case core::FileReadResult::Unreadable:
  case core::FileReadResult::TooLarge:
    break;
  }
  return FileState::Unreadable;
}

/// Says why the file at `path` gave no pipelines; nothing for one that is
/// not there, as on a first run.
void log_unused_file(const char *path, FileState state) noexcept {
  switch (state) {
  case FileState::Unreadable:
    core::log_path_diagnostic(core::LogLevel::Warning, "renderer", path,
                              "the pipelines kept here could not be read, so "
                              "they are compiled again");
    return;
  case FileState::Damaged:
    core::log_path_diagnostic(core::LogLevel::Warning, "renderer", path,
                              "the pipelines kept here are damaged, so they "
                              "are compiled again");
    return;
  case FileState::OfAnother:
    core::log_path_diagnostic(core::LogLevel::Trace, "renderer", path,
                              "another driver or engine version kept these "
                              "pipelines, so they are compiled again");
    return;
  case FileState::Usable:
  case FileState::Absent:
    return;
  }
}

} // namespace

bool PipelineCache::open(const char *folder,
                         const PipelineCacheOwner &owner) noexcept {
  close();
  char path[sizeof(m_path)] = {};
  const int length =
      (folder == nullptr)
          ? -1
          : std::snprintf(path, sizeof(path), "%s/%s-%04x-%04x.pipelines",
                          folder, owner.backend, owner.vendorId,
                          owner.deviceId);
  if ((length < 0) || (static_cast<std::size_t>(length) >= sizeof(path))) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "pipelines are not kept: their folder's path is too "
                      "long");
    return false;
  }
  if (!m_entries.allocate(kMaxCachedPipelines)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "pipelines are not kept: out of memory");
    return false;
  }
  m_owner = owner;
  // Shorter than the path that begins with it, so it fits as well.
  core::copy_string(m_folder, sizeof(m_folder), folder);
  core::copy_string(m_path, sizeof(m_path), path);
  take_file();
  return true;
}

void PipelineCache::close() noexcept {
  m_owner = PipelineCacheOwner{};
  m_folder[0] = '\0';
  m_path[0] = '\0';
  m_entries.clear();
  m_file.clear();
  m_count = 0U;
  m_bytes = 0U;
  m_counts = PipelineCacheCounts{};
  m_changed = false;
  m_fullLogged = false;
}

void PipelineCache::take_file() noexcept {
  FileView file{};
  const FileState state = read_file(m_path, m_owner, &m_file, &file);
  if (state != FileState::Usable) {
    m_file.clear();
    log_unused_file(m_path, state);
    return;
  }
  const char *data = file.bytes;
  for (std::uint32_t i = 0U; i < file.count; ++i) {
    const FileRecord record = file.at(i);
    if (!fits(record.size)) {
      return;
    }
    Entry &entry = m_entries[m_count];
    entry.id = record.id;
    entry.hash = record.hash;
    entry.data = data;
    entry.size = record.size;
    ++m_count;
    m_bytes += record.size;
    data += record.size;
  }
}

std::size_t PipelineCache::index_of(std::uint64_t id) const noexcept {
  const Entry *entries = m_entries.data();
  std::size_t index = 0U;
  while ((index < m_count) && (entries[index].id != id)) {
    ++index;
  }
  return index;
}

std::uint32_t PipelineCache::request(std::uint64_t id) noexcept {
  const std::size_t index = index_of(id);
  if (index < m_count) {
    return m_entries[index].size;
  }
  ++m_counts.compiled;
  return 0U;
}

bool PipelineCache::read(std::uint64_t id, void *out,
                         std::uint32_t size) noexcept {
  const std::size_t index = index_of(id);
  if ((index == m_count) || (out == nullptr) ||
      (m_entries[index].size != size)) {
    return false;
  }
  Entry &entry = m_entries[index];
  if (bytes_hash(entry.data, entry.size) != entry.hash) {
    core::log_path_diagnostic(core::LogLevel::Warning, "renderer", m_path,
                              "a pipeline kept here is damaged, so it is "
                              "compiled again");
    drop(index);
    m_changed = true;
    ++m_counts.compiled;
    return false;
  }
  std::memcpy(out, entry.data, size);
  entry.used = true;
  ++m_counts.reused;
  return true;
}

void PipelineCache::drop(std::size_t index) noexcept {
  m_bytes -= m_entries[index].size;
  --m_count;
  for (std::size_t i = index; i < m_count; ++i) {
    m_entries[i] = std::move(m_entries[i + 1U]);
  }
  m_entries[m_count] = Entry{};
}

/// Whether one more of `size` bytes stays within both limits.
bool PipelineCache::fits(std::uint32_t size) const noexcept {
  return (m_count < kMaxCachedPipelines) &&
         ((m_bytes + size) <= kMaxCachedPipelineBytes);
}

/// Makes one more of `size` bytes fit by dropping pipelines this run has not
/// used, the one unused for longest first. False, with none dropped, when
/// those it has used leave no room.
bool PipelineCache::make_room(std::uint32_t size) noexcept {
  std::size_t used = 0U;
  std::size_t usedBytes = 0U;
  for (std::size_t i = 0U; i < m_count; ++i) {
    if (m_entries[i].used) {
      ++used;
      usedBytes += m_entries[i].size;
    }
  }
  if ((used == kMaxCachedPipelines) ||
      ((usedBytes + size) > kMaxCachedPipelineBytes)) {
    return false;
  }
  std::size_t index = m_count;
  while (!fits(size)) {
    --index;
    if (!m_entries[index].used) {
      drop(index);
    }
  }
  return true;
}

/// Adds a pipeline that make_room made room for; false without memory.
bool PipelineCache::add(std::uint64_t id, std::uint64_t hash, const void *data,
                        std::uint32_t size) noexcept {
  Entry entry{};
  if (!entry.own.allocate(size)) {
    return false;
  }
  std::memcpy(entry.own.data(), data, size);
  entry.id = id;
  entry.hash = hash;
  entry.data = entry.own.data();
  entry.size = size;
  entry.used = true;
  m_entries[m_count] = std::move(entry);
  ++m_count;
  m_bytes += size;
  return true;
}

void PipelineCache::keep(std::uint64_t id, const void *data,
                         std::uint32_t size) noexcept {
  if ((m_path[0] == '\0') || (data == nullptr) || (size == 0U)) {
    return;
  }
  const std::uint64_t hash = bytes_hash(data, size);
  const std::size_t index = index_of(id);
  if (index < m_count) {
    Entry &entry = m_entries[index];
    if ((entry.size == size) && (entry.hash == hash)) {
      entry.used = true;
      return;
    }
    drop(index);
  }
  m_changed = true;
  if ((!make_room(size) || !add(id, hash, data, size)) && !m_fullLogged) {
    m_fullLogged = true;
    char text[160] = {};
    std::snprintf(text, sizeof(text),
                  "no room to keep more pipelines: %u of them take %.1f MB; "
                  "further ones are compiled again in the next run",
                  static_cast<unsigned>(m_count),
                  static_cast<double>(m_bytes) / (1024.0 * 1024.0));
    core::log_message(core::LogLevel::Warning, "renderer", text);
  }
}

/// Replaces the file, whole or not at all, with what is held here in its
/// order.
bool PipelineCache::write_file() const noexcept {
  core::NothrowBuffer<char> index{};
  if (!index.allocate(sizeof(FileHeader) + (m_count * sizeof(FileRecord)))) {
    return false;
  }
  char *to = index.data() + sizeof(FileHeader);
  for (std::size_t i = 0U; i < m_count; ++i) {
    const Entry &entry = m_entries[i];
    const FileRecord record{entry.id, entry.hash, entry.size, 0U};
    std::memcpy(to, &record, sizeof(record));
    to += sizeof(record);
  }
  FileHeader header{};
  std::memcpy(header.magic, kFileMagic, sizeof(kFileMagic));
  header.count = static_cast<std::uint32_t>(m_count);
  header.owner = m_owner;
  std::memcpy(index.data(), &header, sizeof(header));
  header.hash = index_hash(index.data(), index.size());
  std::memcpy(index.data(), &header, sizeof(header));

  core::AtomicFileWriter file{};
  if (!file.begin(m_path) || !file.write(index.data(), index.size())) {
    return false;
  }
  for (std::size_t i = 0U; i < m_count; ++i) {
    if (!file.write(m_entries[i].data, m_entries[i].size)) {
      return false;
    }
  }
  return file.commit();
}

/// Takes along what the file holds and this cache does not: what another
/// program added since this one opened it, and would lose to whichever of
/// them saves last. Only as much as there is room for, because a full cache
/// finds in it what it dropped to make room, too.
void PipelineCache::take_additions() noexcept {
  core::NothrowBuffer<char> text{};
  FileView theirs{};
  static_cast<void>(read_file(m_path, m_owner, &text, &theirs));
  const char *data = theirs.bytes;
  for (std::uint32_t i = 0U; i < theirs.count; ++i) {
    const FileRecord record = theirs.at(i);
    if (fits(record.size) && (index_of(record.id) == m_count) &&
        (bytes_hash(data, record.size) == record.hash)) {
      static_cast<void>(add(record.id, record.hash, data, record.size));
    }
    data += record.size;
  }
}

bool PipelineCache::save() noexcept {
  if (!m_changed) {
    return true;
  }
  take_additions();
  std::stable_partition(m_entries.data(), m_entries.data() + m_count,
                        [](const Entry &entry) { return entry.used; });
  if (!core::create_directories_durably(m_folder) || !write_file()) {
    core::log_path_diagnostic(core::LogLevel::Warning, "renderer", m_path,
                              "this run's pipelines could not be kept, so "
                              "they are compiled again in the next");
    return false;
  }
  m_changed = false;
  return true;
}

} // namespace engine::renderer

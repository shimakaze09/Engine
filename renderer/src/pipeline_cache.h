// Keeps the form the graphics driver compiled each pipeline into, so that a
// later run can hand it back instead of having the pipeline compiled again:
// in memory while the device lives, and between runs in one file for each
// backend and GPU. It names pipelines by whatever ids its caller does, and
// knows no graphics API.
//
// A driver may crash on such data when it is damaged or came from another
// driver, so none reaches one unchecked: the file says whose pipelines it
// holds, and each pipeline carries the hash of its bytes.

#pragma once

#include "engine/core/nothrow_buffer.h"

#include <cstddef>
#include <cstdint>

namespace engine::renderer {

/// The most pipelines a cache holds, and the most bytes they take together,
/// in memory as in the file: 16 KB each on average, where the sample's took
/// 17 KB on Vulkan and 5 KB on Direct3D 12 (GTX 980). Past either limit the
/// pipelines that have gone unused for longest make room.
inline constexpr std::size_t kMaxCachedPipelines = 4096U;
inline constexpr std::size_t kMaxCachedPipelineBytes = 64U * 1024U * 1024U;

/// Whose pipelines a cache holds. Those of any other owner are of no use to
/// this one, so a file that names another is started anew. The file holds
/// this struct as it is.
struct PipelineCacheOwner final {
  /// The graphics API, such as "vulkan". Part of the file's name, as the
  /// GPU's ids are.
  char backend[16] = {};
  /// The PCI ids of the GPU's maker and model.
  std::uint32_t vendorId = 0U;
  std::uint32_t deviceId = 0U;
  /// The version of the GPU's driver; 0 where the system does not tell it,
  /// which leaves the driver to refuse what an older one compiled.
  std::uint64_t driverVersion = 0U;
  /// The version of what gives pipelines their ids, which mean nothing to
  /// another version.
  std::uint32_t idVersion = 0U;
  /// A 32-bit program's driver may compile to another form than a 64-bit
  /// program's under the same version.
  std::uint32_t pointerBytes = sizeof(void *);
};

/// How the pipelines a cache was asked about came to be, whether it was
/// open or closed.
struct PipelineCacheCounts final {
  /// Those whose stored form the driver was handed.
  std::uint32_t reused = 0U;
  /// Those there was none for, so that the driver compiled them.
  std::uint32_t compiled = 0U;
};

/// One device's pipelines. All of it runs on the thread that creates them.
/// open and save read and write the file, for when the device starts and
/// ends; no other call touches it. keep allocates room for a pipeline it did
/// not hold, a small part of what creating one costs.
class PipelineCache final {
public:
  PipelineCache() noexcept = default;
  ~PipelineCache() noexcept = default;

  PipelineCache(const PipelineCache &) = delete;
  PipelineCache &operator=(const PipelineCache &) = delete;
  PipelineCache(PipelineCache &&) = delete;
  PipelineCache &operator=(PipelineCache &&) = delete;

  /// Forgets what it holds and takes what earlier runs kept for `owner` in
  /// `folder`, which need not exist yet. A file that is another owner's,
  /// damaged or unreadable gives nothing, which is logged, and the next save
  /// replaces it. False, logged, with the cache closed, only when its table
  /// finds no memory or the file's path does not fit.
  bool open(const char *folder, const PipelineCacheOwner &owner) noexcept;

  /// Forgets everything and stops taking pipelines until the next open. What
  /// was not saved is lost.
  void close() noexcept;

  /// How many bytes it holds for pipeline `id`, which is about to be
  /// created, for read to copy; 0 when the driver has to compile it.
  std::uint32_t request(std::uint64_t id) noexcept;

  /// Copies them into `out`, whose `size` must be what request gave. False,
  /// with `out` untouched, when it is not, or when the bytes are damaged,
  /// which is logged and forgets them: the driver has to compile it then.
  bool read(std::uint64_t id, void *out, std::uint32_t size) noexcept;

  /// Takes the form the driver gives for the pipeline `id` it just created,
  /// in place of any held. Nothing while closed. A pipeline there is no room
  /// or memory for is dropped, which is logged once.
  void keep(std::uint64_t id, const void *data, std::uint32_t size) noexcept;

  /// Writes the file when it differs from what is held here, with the
  /// pipelines this run used first. Those another program added to it since
  /// open are taken along as far as there is room. The file is replaced
  /// whole or, on a failure, left as it was: false then, logged.
  bool save() noexcept;

  /// How many pipelines it holds, and their bytes.
  std::size_t count() const noexcept { return m_count; }
  std::size_t bytes() const noexcept { return m_bytes; }

  /// Since it was last opened or closed.
  PipelineCacheCounts counts() const noexcept { return m_counts; }

private:
  struct Entry final {
    std::uint64_t id = 0U;
    std::uint64_t hash = 0U;
    /// In m_file, or in `own` for a pipeline this run kept.
    const char *data = nullptr;
    std::uint32_t size = 0U;
    /// Read or kept in this run, so it is not dropped to make room.
    bool used = false;
    core::NothrowBuffer<char> own{};
  };

  std::size_t index_of(std::uint64_t id) const noexcept;
  void take_file() noexcept;
  void drop(std::size_t index) noexcept;
  bool fits(std::uint32_t size) const noexcept;
  bool make_room(std::uint32_t size) noexcept;
  bool add(std::uint64_t id, std::uint64_t hash, const void *data,
           std::uint32_t size) noexcept;
  void take_additions() noexcept;
  bool write_file() const noexcept;

  PipelineCacheOwner m_owner{};
  /// The folder and the file in it; empty while closed.
  char m_folder[1024] = {};
  char m_path[1024] = {};
  /// The file as open read it, which the entries it gave point into.
  core::NothrowBuffer<char> m_file{};
  /// kMaxCachedPipelines of them, the first m_count in use, in the order of
  /// the file and then of this run.
  core::NothrowBuffer<Entry> m_entries{};
  std::size_t m_count = 0U;
  std::size_t m_bytes = 0U;
  PipelineCacheCounts m_counts{};
  /// Whether it holds anything the file does not.
  bool m_changed = false;
  bool m_fullLogged = false;
};

} // namespace engine::renderer

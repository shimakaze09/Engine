// Implements the session's half of an asset move, declared in
// asset_relocation.h: finding the catalogued assets a move carries, and
// moving their records and loaded entries to the new path.

#include "engine/runtime/asset_relocation.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_references.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/shader_system.h"

namespace engine::runtime {

namespace {

constexpr const char *kChannel = "assets";

/// A canonical virtual path, the size of a catalog record's.
using RecordPath = char[sizeof(content::AssetMetadata::filePath)];

/// The length of `path`'s folder part, the final '/' excluded; 0 when it
/// has none.
std::size_t folder_length(const char *path) noexcept {
  const char *slash = std::strrchr(path, '/');
  return (slash != nullptr) ? static_cast<std::size_t>(slash - path) : 0U;
}

/// The file name at the end of `path`, after its final '/'.
const char *file_name(const char *path) noexcept {
  const char *slash = std::strrchr(path, '/');
  return (slash != nullptr) ? slash + 1 : path;
}

/// The length of `name`'s stem: everything before its last '.'.
std::size_t stem_length(const char *name) noexcept {
  const char *dot = std::strrchr(name, '.');
  return (dot != nullptr) ? static_cast<std::size_t>(dot - name)
                          : std::strlen(name);
}

/// The move's from and to paths in their canonical spelling, which is how
/// a record stores its path.
struct CanonicalMove final {
  RecordPath from = {};
  RecordPath to = {};
  bool ok = false;
};

CanonicalMove canonical_move(const AssetMove &move) noexcept {
  CanonicalMove out{};
  out.ok =
      (move.fromVirtualPath != nullptr) && (move.toVirtualPath != nullptr) &&
      core::canonical_virtual_path(move.fromVirtualPath, out.from,
                                   sizeof(out.from)) &&
      core::canonical_virtual_path(move.toVirtualPath, out.to, sizeof(out.to));
  return out;
}

/// True when the move carries the record at canonical `path` with
/// identity `ref`: everything under a moved folder; a moved file itself;
/// and the cooked outputs beside a moved source, which carry its GUID.
bool carries(const CanonicalMove &canonical, const AssetMove &move,
             const char *path, const core::AssetRef &ref) noexcept {
  const std::size_t fromLength = std::strlen(canonical.from);
  if (move.folder) {
    return (std::strncmp(path, canonical.from, fromLength) == 0) &&
           (path[fromLength] == '/');
  }
  if (std::strcmp(path, canonical.from) == 0) {
    return true;
  }
  const std::size_t folder = folder_length(canonical.from);
  return core::asset_guid_is_valid(move.sourceGuid) &&
         (ref.guid == move.sourceGuid) && (folder_length(path) == folder) &&
         (std::strncmp(path, canonical.from, folder) == 0);
}

/// The part of the cooked output's name `name` that tells it from its
/// source's others, with the dot before it: ".walk.anim" for
/// "hero.walk.anim". It is the part `localId` is made of, so it is found
/// whatever comes before it, which is no more the source's stem after a
/// rename outside the engine. nullptr when there is none.
const char *output_suffix(const char *name, std::uint64_t localId) noexcept {
  const char *dot = std::strchr(name, '.');
  while ((dot != nullptr) && (content::asset_local_id(dot + 1) != localId)) {
    dot = std::strchr(dot + 1, '.');
  }
  return dot;
}

/// Writes where the move puts the cooked output `ref` at canonical `path`:
/// where its source went, named after the source's new name. A moved source
/// keeps its name, so its outputs keep theirs; a renamed one's outputs take
/// the new stem before what tells them apart, as the packer's cook under the
/// new name names them. 0 when nothing in the name of an output of a renamed
/// source does.
int output_destination(const CanonicalMove &canonical, const char *path,
                       const core::AssetRef &ref, RecordPath &out) noexcept {
  const int folder = static_cast<int>(folder_length(canonical.to));
  const char *name = file_name(path);
  const char *fromName = file_name(canonical.from);
  const char *toName = file_name(canonical.to);
  if (std::strcmp(fromName, toName) == 0) {
    return std::snprintf(out, sizeof(out), "%.*s/%s", folder, canonical.to,
                         name);
  }
  const char *suffix = output_suffix(name, ref.localId);
  if (suffix == nullptr) {
    return 0;
  }
  return std::snprintf(out, sizeof(out), "%.*s/%.*s%s", folder, canonical.to,
                       static_cast<int>(stem_length(toName)), toName, suffix);
}

/// Writes where the move puts the record of `ref` at canonical `path`; false
/// when that does not fit a record.
bool destination(const CanonicalMove &canonical, const AssetMove &move,
                 const char *path, const core::AssetRef &ref,
                 RecordPath &out) noexcept {
  int written = 0;
  if (move.folder) {
    written = std::snprintf(out, sizeof(out), "%s%s", canonical.to,
                            path + std::strlen(canonical.from));
  } else if (std::strcmp(path, canonical.from) == 0) {
    written = std::snprintf(out, sizeof(out), "%s", canonical.to);
  } else {
    written = output_destination(canonical, path, ref, out);
  }
  return (written > 0) && (static_cast<std::size_t>(written) < sizeof(out));
}

/// Adds `id` to the first `*count` of `ids` unless it is there, counting
/// it past `maxIds` without storing it.
void add_unique(content::AssetId id, content::AssetId *ids,
                std::size_t maxIds, std::size_t *count,
                std::size_t *stored) noexcept {
  for (std::size_t i = 0U; i < *stored; ++i) {
    if (ids[i] == id) {
      return;
    }
  }
  if (*stored < maxIds) {
    ids[(*stored)++] = id;
  }
  ++*count;
}

/// Logs that the record `id` could not follow its file to `to`.
void log_refused(content::AssetId id, const char *to,
                 const char *why) noexcept {
  char message[256] = {};
  std::snprintf(message, sizeof(message),
                "asset move: the record of asset 0x%016llX could not follow "
                "its file (%s); it is found again when the project is next "
                "opened",
                static_cast<unsigned long long>(id), why);
  core::log_path_diagnostic(core::LogLevel::Warning, kChannel, to, message);
}

/// Moves what the session loaded from `record`, whose catalog record is
/// already at `virtualPath`, to that path: the programs a surface was
/// loaded into, or the database's entries, resolving the OS path a mesh's
/// loads read through the mount. `from` is the path the record had.
void relocate_loaded(renderer::AssetDatabase *database,
                     const content::AssetMetadata &record, const char *from,
                     const char *virtualPath) noexcept {
  if (record.typeTag == content::AssetTypeTag::Surface) {
    // A path the shader system cannot hold is logged there.
    static_cast<void>(renderer::relocate_shader_source(from, virtualPath));
    return;
  }
  if (database == nullptr) {
    return;
  }
  const content::AssetId id = record.assetId;
  char osPath[sizeof(RecordPath)] = {};
  if (!core::vfs_resolve_os_path(virtualPath, osPath, sizeof(osPath)) ||
      !renderer::relocate_asset_sources(database, id, virtualPath, osPath)) {
    core::log_path_diagnostic(core::LogLevel::Warning, kChannel, virtualPath,
                              "asset move: a loaded entry kept its old path; "
                              "it reloads from the new one when next "
                              "requested");
  }
}

} // namespace

bool moved_asset_path(const content::AssetCatalog &catalog,
                      const AssetMove &move, const char *virtualPath,
                      char *out, std::size_t outSize) noexcept {
  const CanonicalMove canonical = canonical_move(move);
  RecordPath path = {};
  if (!canonical.ok || (virtualPath == nullptr) || (out == nullptr) ||
      !core::canonical_virtual_path(virtualPath, path, sizeof(path))) {
    return false;
  }
  // A folder moves whole, so everything under it goes, catalogued or
  // not, and so does a moved file; the outputs beside it go only when the
  // catalog says they carry its identity.
  const content::AssetMetadata *record =
      content::find_asset_metadata_by_path(&catalog, path);
  const core::AssetRef ref =
      (record != nullptr) ? record->ref : core::AssetRef{};
  RecordPath to = {};
  if (!carries(canonical, move, path, ref) ||
      !destination(canonical, move, path, ref, to)) {
    return false;
  }
  const int written = std::snprintf(out, outSize, "%s", to);
  return (written > 0) && (static_cast<std::size_t>(written) < outSize);
}

std::size_t find_moved_asset_referrers(const content::AssetCatalog &catalog,
                                       const AssetMove &move,
                                       content::AssetId *outIds,
                                       std::size_t maxIds) noexcept {
  const CanonicalMove canonical = canonical_move(move);
  std::size_t count = 0U;
  std::size_t stored = 0U;
  const std::size_t records = content::asset_catalog_record_count(&catalog);
  for (std::size_t i = 0U; canonical.ok && (i < records); ++i) {
    const content::AssetMetadata &record =
        *content::asset_catalog_record(&catalog, i);
    RecordPath path = {};
    if (!core::canonical_virtual_path(record.filePath.data(), path,
                                      sizeof(path)) ||
        !carries(canonical, move, path, record.ref)) {
      continue;
    }
    const std::size_t found =
        content::find_asset_referrers(&catalog, record.assetId, nullptr, 0U);
    std::unique_ptr<content::AssetId[]> referrers(
        new (std::nothrow) content::AssetId[found + 1U]);
    if (referrers == nullptr) {
      return maxIds + 1U; // reads as too many, which the caller refuses
    }
    const std::size_t read = content::find_asset_referrers(
        &catalog, record.assetId, referrers.get(), found);
    for (std::size_t r = 0U; r < std::min(read, found); ++r) {
      add_unique(referrers[r], outIds, maxIds, &count, &stored);
    }
  }
  return count;
}

AssetRelocationReport relocate_moved_assets(content::AssetCatalog *catalog,
                                            renderer::AssetDatabase *database,
                                            const AssetMove &move) noexcept {
  AssetRelocationReport report{};
  const CanonicalMove canonical = canonical_move(move);
  if ((catalog == nullptr) || !canonical.ok) {
    return report;
  }
  // One pass, relocating as it goes: a record moved to its new path is
  // never carried again, since the packer refuses a move into the moved
  // folder or onto anything that exists, and relocation keeps the order.
  const std::size_t count = content::asset_catalog_record_count(catalog);
  for (std::size_t i = 0U; i < count; ++i) {
    const content::AssetMetadata &record =
        *content::asset_catalog_record(catalog, i);
    RecordPath path = {};
    if (!core::canonical_virtual_path(record.filePath.data(), path,
                                      sizeof(path)) ||
        !carries(canonical, move, path, record.ref)) {
      continue;
    }
    RecordPath to = {};
    if (!destination(canonical, move, path, record.ref, to)) {
      log_refused(record.assetId, canonical.to,
                  "its new path is too long, or its name does not tell which "
                  "of its source's outputs it is");
      ++report.refused;
      continue;
    }
    // Relocating rewrites the record's path, which is what the session
    // loaded a surface by.
    RecordPath from = {};
    std::memcpy(from, record.filePath.data(), sizeof(from));
    const content::AssetId id = record.assetId;
    const content::AssetRelocation result =
        content::relocate_asset(catalog, id, to);
    if (result != content::AssetRelocation::Relocated) {
      log_refused(id, to,
                  (result == content::AssetRelocation::PathTaken)
                      ? "another asset is recorded at its new path"
                      : "its new path names no asset");
      ++report.refused;
      continue;
    }
    relocate_loaded(database, record, from, to);
    ++report.relocated;
  }
  return report;
}

} // namespace engine::runtime

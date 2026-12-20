// Implements the session's half of an asset move, declared in
// asset_relocation.h: finding the catalogued assets a move carries, and
// moving their records and loaded entries to the new path.

#include "engine/runtime/asset_relocation.h"

#include <cstdio>
#include <cstring>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_references.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/asset_database.h"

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

/// Writes where the move puts the record at canonical `path`; false when
/// that does not fit a record.
bool destination(const CanonicalMove &canonical, const AssetMove &move,
                 const char *path, RecordPath &out) noexcept {
  int written = 0;
  if (move.folder) {
    written = std::snprintf(out, sizeof(out), "%s%s", canonical.to,
                            path + std::strlen(canonical.from));
  } else if (std::strcmp(path, canonical.from) == 0) {
    written = std::snprintf(out, sizeof(out), "%s", canonical.to);
  } else {
    // An output keeps its name and goes where its source went.
    written = std::snprintf(out, sizeof(out), "%.*s/%s",
                            static_cast<int>(folder_length(canonical.to)),
                            canonical.to, path + folder_length(path) + 1U);
  }
  return (written > 0) && (static_cast<std::size_t>(written) < sizeof(out));
}

/// True when something names `record` by its path: a script, which Lua
/// requires by path, or a controller or clip a document names.
bool named_by_path(const content::AssetCatalog &catalog,
                   const content::AssetMetadata &record) noexcept {
  switch (record.typeTag) {
  case content::AssetTypeTag::Script:
    return true;
  case content::AssetTypeTag::AnimationController:
  case content::AssetTypeTag::Animation:
    return content::find_asset_referrers(&catalog, record.assetId, nullptr,
                                         0U) > 0U;
  default:
    return false;
  }
}

/// Logs that the record `id` could not follow its file to `to`.
void log_refused(content::AssetId id, const char *to,
                 const char *why) noexcept {
  char message[192] = {};
  std::snprintf(message, sizeof(message),
                "asset move: the record of asset 0x%016llX could not follow "
                "its file (%s); it is found again when the project is next "
                "opened",
                static_cast<unsigned long long>(id), why);
  core::log_path_diagnostic(core::LogLevel::Warning, kChannel, to, message);
}

/// Moves the loaded entries of `id` to `virtualPath`, resolving the OS
/// path a mesh's loads read through the mount.
void relocate_entries(renderer::AssetDatabase *database, content::AssetId id,
                      const char *virtualPath) noexcept {
  if (database == nullptr) {
    return;
  }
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

bool find_asset_named_by_path(const content::AssetCatalog &catalog,
                              const AssetMove &move, char *outPath,
                              std::size_t outPathSize) noexcept {
  const CanonicalMove canonical = canonical_move(move);
  if (!canonical.ok) {
    return false;
  }
  const std::size_t count = content::asset_catalog_record_count(&catalog);
  for (std::size_t i = 0U; i < count; ++i) {
    const content::AssetMetadata &record =
        *content::asset_catalog_record(&catalog, i);
    RecordPath path = {};
    if (core::canonical_virtual_path(record.filePath.data(), path,
                                     sizeof(path)) &&
        carries(canonical, move, path, record.ref) &&
        named_by_path(catalog, record)) {
      if ((outPath != nullptr) && (outPathSize > 0U)) {
        std::snprintf(outPath, outPathSize, "%s", path);
      }
      return true;
    }
  }
  return false;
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
    if (!destination(canonical, move, path, to)) {
      log_refused(record.assetId, canonical.to, "its new path is too long");
      ++report.refused;
      continue;
    }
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
    relocate_entries(database, id, to);
    ++report.relocated;
  }
  return report;
}

} // namespace engine::runtime

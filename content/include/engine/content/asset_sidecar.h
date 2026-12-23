// Declares the authored source-side sidecar: the file that owns an
// asset's persistent identity. "<asset>.meta" sits beside the asset it
// names, the same convention Unity uses, and a folder gets one too.
//
// The sidecar is authored data, not derived. It is committed, a human may
// edit it, and it is written only inside an explicit import, migration or
// Duplicate transaction — never by a read, a load or a cook. The cook's
// own record is ".cookmeta" and is regenerated freely; nothing there is
// identity.
//
// Reading reports why it failed rather than returning a default, because
// the three failures need different handling: an asset with no sidecar
// yet is waiting for an import, an unreadable one must not be overwritten
// with a fresh identity, and a malformed one is a repair job. Silently
// generating an identity for any of them would rename the asset behind
// the author's back and break every reference to it.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/content/asset_identity.h"
#include "engine/content/asset_metadata.h"

namespace engine::content {

/// Schema of the sidecar document. Bumped when its fields change; a
/// reader refuses a version it does not know rather than guessing.
inline constexpr std::uint32_t kAssetSidecarSchemaVersion = 1U;

/// Longest sidecar document this reader accepts. A sidecar holds an
/// identity and a handful of settings; anything larger is not one.
inline constexpr std::size_t kMaxAssetSidecarBytes = 64U * 1024U;

/// The authored sidecar's contents.
struct AssetSidecar final {
  std::uint32_t schemaVersion = kAssetSidecarSchemaVersion;
  /// The asset's persistent identity. Survives rename, move, a case-only
  /// rename and every content edit.
  AssetGuid guid{};
  /// True for a directory's sidecar. A folder has an identity so it can
  /// be renamed without breaking what hangs off it, and so per-folder
  /// import settings have somewhere to live.
  bool folder = false;
  /// How this source is cooked, when it is a mesh source. Authored: the
  /// cook reads it from here and never writes it back, so deleting every
  /// cooked output loses nothing an author typed. Absent for a source
  /// with no settings of its own, which then cooks at the defaults.
  bool hasMeshImport = false;
  MeshImportSettings meshImport{};
  /// How this source loads, when it is a texture source; absent for one
  /// with no settings of its own, which loads at the defaults. Only the
  /// block for the asset's own type (asset_import_settings.h) is read or
  /// written.
  bool hasTextureImport = false;
  TextureImportSettings textureImport{};
  /// How this source decodes, when it is a sound source; absent for one
  /// with no settings of its own, which decodes at the defaults.
  bool hasAudioImport = false;
  AudioImportSettings audioImport{};
  /// The author's labels, as Unity's Asset Labels: searchable in the
  /// editor and loaded into the catalog as tags. Written only when there
  /// are any, so an unlabelled sidecar is byte for byte what it was.
  AssetLabels labels{};
};

/// Why a sidecar read did not produce a sidecar.
enum class SidecarReadResult : std::uint8_t {
  Ok,
  /// Nothing at the path. The ordinary state of an asset that has not
  /// been imported yet; never a fault by itself.
  Absent,
  /// Present but could not be read, or larger than a sidecar can be. The
  /// bytes on disk may still be good, so the caller must not write over
  /// them.
  Unreadable,
  /// Read, but not a sidecar this schema understands: bad JSON, a missing
  /// or malformed guid, or a schema version from the future. A repair
  /// job, never a reason to mint a new identity.
  Malformed,
};

/// Builds "<assetOsPath>.meta" into `out`; false with `out` emptied when
/// the argument is null or the result does not fit whole.
bool asset_sidecar_path(const char *assetOsPath, char *out,
                        std::size_t capacity) noexcept;

/// True when `path` names a sidecar itself ("<asset>.meta"), which tools
/// that list assets hide as Unity's Project window hides its .meta files.
/// False for null or a path that is only the suffix.
bool is_asset_sidecar_path(const char *path) noexcept;

/// Reads the sidecar beside `assetOsPath`. `*out` is left untouched for
/// every result but Ok. A key this build does not read (a newer build's,
/// or a typo) is named in a logged Warning. The "importSettings" block is
/// read as the settings of the asset's type, which its path names; a block
/// on a type with no settings, a value that will not read, or a block
/// "version" newer than this build's is Malformed.
SidecarReadResult read_asset_sidecar(const char *assetOsPath,
                                     AssetSidecar *out) noexcept;

/// The identity in the sidecar beside `assetOsPath`; nil when there is none,
/// and when it does not read, of which only read_asset_sidecar says why.
AssetGuid asset_sidecar_guid(const char *assetOsPath) noexcept;

/// Writes the sidecar beside `assetOsPath` through a staged atomic
/// replacement, so an interrupted write leaves the previous identity
/// intact rather than a truncated file. Refuses a nil guid: a sidecar
/// that names no identity is worse than none, because a reader would
/// take it as authoritative. Top-level members of the sidecar on disk that
/// this build does not read are carried into the new one verbatim, so an
/// older build never erases what a newer one wrote. Refuses settings for a
/// type other than the asset's own.
///
/// Call this ONLY from an import, migration or Duplicate transaction.
bool write_asset_sidecar(const char *assetOsPath,
                         const AssetSidecar &sidecar) noexcept;

/// What create_asset_sidecar did.
enum class SidecarCreateResult : std::uint8_t {
  Created,
  /// One is there already, and was left as it is, whatever it holds.
  AlreadyThere,
  /// Nothing was written, for a reason write_asset_sidecar fails for.
  Failed,
};

/// write_asset_sidecar for an asset that has none: it looks once more when
/// only the rename is left, so a sidecar another program put there meanwhile,
/// as a copy of the asset does a moment after the asset, is kept. Call it
/// only from an import.
SidecarCreateResult create_asset_sidecar(const char *assetOsPath,
                                         const AssetSidecar &sidecar) noexcept;

/// Puts the identity `guid` in the place of the one in the sidecar beside
/// `assetOsPath`, through a staged atomic replacement, and keeps every other
/// byte of it. False, with the sidecar as it was, for a nil guid, a sidecar
/// that does not read, and one that cannot be written, which is logged.
///
/// Call it only from an import, for a copy that came with the sidecar of what
/// it was copied of: whatever refers to the identity it had no longer finds it
/// here.
bool replace_asset_sidecar_guid(const char *assetOsPath,
                                const AssetGuid &guid) noexcept;

} // namespace engine::content

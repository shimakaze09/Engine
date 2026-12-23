// Declares the record of which identity each file and folder of a project had
// when it was last taken in. A sidecar is moved and copied along with what it
// names, so it cannot say whether that is the asset or a copy of it; what was
// there before can (identify_assets). The record is one machine's memory of a
// project, never a part of it: without it copies are reported, and left for
// their author to part.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "engine/content/asset_identity.h"

namespace engine::content {

/// A file or folder, and the identity its sidecar gave it.
struct KnownIdentity final {
  /// From the project's asset folder, '/'-separated.
  std::string path{};
  AssetGuid guid{};
  /// What it and its sidecar together added to content_signature then. While
  /// they add the same, the sidecar need not be read again to know what it
  /// says. The sidecar alone would not do: a copy put over another asset may
  /// bring one of the same size and time as the one it replaces.
  std::uint64_t signature = 0U;

  friend bool operator==(const KnownIdentity &,
                         const KnownIdentity &) = default;
};

/// Each path once, in the order of their bytes.
using KnownIdentities = std::vector<KnownIdentity>;

/// The one at `path`; nullptr when nothing is known of it.
const KnownIdentity *find_known_identity(const KnownIdentities &known,
                                         const std::string &path) noexcept;

/// Puts identities collected in any order into that of KnownIdentities.
void sort_known_identities(KnownIdentities *known);

/// Reads what write_known_identities left at `osPath`. Empty when no file is
/// there, and, with a Warning in the log, when it cannot be read or is not
/// one whole record of this version. Reads the disk and allocates: cold path.
KnownIdentities read_known_identities(const char *osPath);

/// Replaces the record at `osPath` atomically, in a folder that must exist.
/// What the file cannot hold is left out: a path with a line break, and one
/// with a nil identity. False when it could not be written; the previous
/// record stays then.
bool write_known_identities(const char *osPath, const KnownIdentities &known);

} // namespace engine::content

// Declares how a copy is told from what it was copied of, when the sidecars of
// both hold one identity: by which of them had it when the project was last
// taken in. This only tells; identification reads the sidecars and writes what
// comes of it.

#pragma once

#include <string>
#include <vector>

#include "engine/content/asset_identity.h"
#include "engine/content/known_identities.h"

namespace engine::content {

/// A path whose sidecar holds the identity of the asset at another.
struct CopiedIdentity final {
  std::string path{};
  /// The path that keeps the identity.
  std::string original{};
  /// The identity `path` had before the copy was put there, for it to have
  /// again; nil when it had none, or another path holds that one now.
  AssetGuid former{};
};

/// What find_copied_identities tells; each list in the order of its paths.
struct CopiedIdentities final {
  std::vector<CopiedIdentity> copies{};
  /// Paths that hold the identity of one that cannot be looked at now: they
  /// may be copies of it, or it may have moved there.
  std::vector<std::string> untold{};
};

/// Tells the copies among `present`, the identities the sidecars of a project
/// hold now, by `known`, those they held when it was last taken in.
///
/// An identity stays with each path that had it, and any other that holds it
/// is a copy. When none of those holds it any more, the asset moved: of several
/// paths it may have moved to, the shortest keeps it, since a file manager
/// lengthens the name of a copy, and of two as long the first. An identity that
/// was nowhere before tells nothing about who has it now, so whoever they are,
/// they are no copies here. `unread` are the ones of `known` that are still
/// there while their sidecar, or the folder it is in, cannot be read.
CopiedIdentities find_copied_identities(const KnownIdentities &known,
                                        const KnownIdentities &present,
                                        const KnownIdentities &unread);

} // namespace engine::content

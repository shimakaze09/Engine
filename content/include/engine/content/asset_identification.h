// Declares identification, the step of an import that gives every authored
// file and folder an identity of its own: a sidecar to each without one, and
// another identity to each copy that came with the sidecar of what it was
// copied of. The editor takes it for the open project whenever it takes in
// what changed there, and asset_packer --init-meta for any folder.
//
// No identity something may refer to is taken away. A sidecar that is there is
// never replaced, not even one that will not read: its bytes may still be
// good, and a second identity would break every reference to the first. Only a
// copy's is changed, and only when the identity it came with stays where it was
// before. For the same reason what is still being copied there is left alone,
// whose own sidecar may come after it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine/content/known_identities.h"

namespace engine::content {

/// What identification makes of a sidecar that is already there.
enum class ExistingSidecars : std::uint8_t {
  /// Goes by its name alone, for a caller whose next step reads each one
  /// and names what is wrong with it, as cataloguing the folder does.
  Trust,
  /// Reads it, and lists one that will not read as a failure.
  Check,
};

/// A file or folder left without an identity of its own.
struct IdentificationFailure final {
  std::string osPath{};
  /// What is wrong with it, to read after its path; static storage.
  const char *why = "";
};

/// A copy that was given an identity of its own.
struct IdentifiedCopy final {
  /// Its path from the root, and that of what it was copied of, which keeps
  /// the identity both had.
  std::string path{};
  std::string original{};
};

/// What identify_assets did.
struct Identification final {
  /// Sidecars written.
  std::size_t created = 0U;
  /// Files and folders that had one already.
  std::size_t alreadyIdentified = 0U;
  /// Files with no identity of their own: a cook's outputs, whose identity
  /// is their source's, and files that are no asset.
  std::size_t skipped = 0U;
  /// Materials and prefabs left without one for now, since a cook that has
  /// not finished may have made them (DocumentMaker::UnfinishedCook).
  std::size_t awaitingCook = 0U;
  /// Those left without one because a cook made them, though no cook stamp
  /// lists them any more (DocumentMaker::FormerCook): cooking their model
  /// again gives them its identity, if it still makes them.
  std::size_t formerCook = 0U;
  /// Files another program is still writing, and folders with such a file
  /// in them, left without one of their own until it is done.
  std::size_t beingWritten = 0U;
  /// The copies whose sidecar was changed, in the order of their paths.
  std::vector<IdentifiedCopy> copies{};
  /// What could not be given one, for the caller to report.
  std::vector<IdentificationFailure> failures{};
  /// The OS paths of the folders that could not be read to their end. What
  /// is in one was left as it is, since the stamp that names a file as an
  /// output may be too.
  std::vector<std::string> unread{};
  /// What the sidecars written and changed add to content_signature(osRoot).
  std::uint64_t signature = 0U;
  /// False when `osRoot` itself is one of them, so nothing was given an
  /// identity.
  bool walked = false;
};

/// Writes a sidecar with a new identity beside every folder, and every file
/// of the form its type is authored in, that has none below `osRoot`. Left
/// out are what is_hidden_content_path hides, a file a cook stamp names as
/// an output, whatever its type, a document a cook made or may have made
/// (document_maker), so a cook may be running meanwhile, and a file still
/// being written. A mesh source that was cooked before it had a sidecar keeps
/// the import settings its cooked record says it was cooked with. Files are
/// met in the order of their paths, so what two machines write differs only
/// in the identities.
///
/// `known`, when given, is what the root's sidecars held at the end of the
/// last identification, empty when that is not known, and what they hold at the
/// end of this one afterwards; it stays as it was when the root is not walked.
/// By it a copy that has its original's identity is told from the original and
/// given one of its own: the one its path had before, if it was put over
/// something else, or a new one, with everything else in its sidecar kept. An
/// identity that several paths hold and none had then is left with all of
/// them, since nothing says whose it is. Without `known` no copy is told.
///
/// Reads and writes files: for an import, never a frame.
Identification identify_assets(const char *osRoot, ExistingSidecars existing,
                               KnownIdentities *known = nullptr) noexcept;

} // namespace engine::content

// Declares the index of which source produced which cooked output.
//
// A cooked file carries no identity of its own: it is regenerable, and
// it belongs to the source that made it. That relationship has to be a
// fact the cook recorded, not a guess from the filename — "hero.mesh"
// beside both "hero.gltf" and "hero.glb" has two equally good-looking
// producers, and so does "hero.walk.anim" beside "hero.gltf" and
// "hero.walk.gltf". A guess picks one silently and binds every
// reference to the wrong asset.
//
// So the cook writes the producing source's GUID and each output's local
// id into the cook stamp, and this index reads them back, together with
// the files the cook read beside the source (its DEP_HASH lines): every
// output of a cook depends on them, and the catalog records that as the
// output's dependency edges. It is built
// from the stamps found under a root, which keeps working when cooked
// data moves out of the source tree into a cache root: the stamps move
// with the outputs they certify.

#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include "engine/content/asset_identity.h"
#include "engine/content/asset_metadata.h"
#include "engine/content/content_walk.h"

namespace engine::content {

/// Map from a cooked output's path, relative to the root it was indexed
/// under, to the AssetRef the cook recorded for it and the files the cook
/// read. It grows with the stamps it reads, so a project of any size is
/// indexed whole; it lives for one mount walk, which is cold work that
/// already allocates.
struct ProvenanceIndex final {
  /// Longest output path the index records; a longer one is counted in
  /// `overflowed`, since the catalog could not record it whole either.
  static constexpr std::size_t kMaxPathLength = 260U;

  struct Entry final {
    std::string relativePath{};
    AssetRef ref{};
    /// The run of `dependencies` the output's stamp recorded.
    std::uint32_t firstDependency = 0U;
    std::uint32_t dependencyCount = 0U;
    /// Whether what the source was cooked to was renamed since, with its
    /// stamp, as outside the engine: the stamp lists the names it had
    /// (StampedNames), and `relativePath` is where this output is now. The
    /// records the cook keeps beside it name the source as it was then, until
    /// it is cooked again.
    bool renamed = false;
  };

  /// Sorted by relativePath once the index is built.
  std::vector<Entry> entries{};
  /// Dependency virtual paths across every stamp; a stamp's outputs share
  /// its run. Paths rather than ids: the catalog says which id a path has
  /// (asset_id_for_path), and that is not the path's hash for an asset
  /// moved this session.
  std::vector<std::string> dependencies{};
  /// Outputs whose path is too long to record; a walk that reports any of
  /// these is incomplete and says so.
  std::size_t overflowed = 0U;
  /// The folders whose stamps could not be looked for. An output they list
  /// lies in the same folder, or below it.
  UnreadFolders unread{};
};

/// Reads the stamp of every cooked asset under `osRoot` and records what each
/// one says produced its outputs, by where they are now. Of several sets of
/// outputs that hold the same assets, those that are copies are left out: a
/// copy is no second home of an asset, and which source it should have is for
/// the cook that makes it anew to say. One is a copy when the model that has
/// the assets' identity lies beside another of them and not beside it, as after
/// a folder was copied whole and its model given an identity of its own, or
/// when it was given other names while another still has those its cook gave.
///
/// Paths are stored relative to `osRoot` with '/' separators, spelled as the
/// disk spells them, as the catalog walk's are. Each dependency is recorded as
/// its virtual path, `mountPrefix/<path under osRoot>`; one outside `osRoot`
/// has no such path and is left out, and without a prefix none is recorded.
/// Returns false when the root itself cannot be read to its end. A folder below
/// it that cannot be is listed in the index, and a stamp that cannot be is
/// skipped, because a cooked output with no readable provenance is reported as
/// unidentified by the caller rather than guessed at here.
bool build_provenance_index(const char *osRoot, const char *mountPrefix,
                            ProvenanceIndex *out) noexcept;

/// Reads the one stamp at `stampOsPath` the way build_provenance_index
/// reads each stamp under `osRoot`: what a single finished cook produced,
/// for cataloguing it without walking the mount again. False, the index
/// empty, when an argument is null or empty or the stamp cannot be read.
bool index_cook_stamp(const char *stampOsPath, const char *osRoot,
                      const char *mountPrefix, ProvenanceIndex *out) noexcept;

/// The index's record for the output at `relativePath`, or nullptr when
/// no stamp claims it.
const ProvenanceIndex::Entry *
find_provenance_entry(const ProvenanceIndex &index,
                      const char *relativePath) noexcept;

/// The AssetRef the cook recorded for the output at `relativePath`, or a
/// nil ref when no stamp claims it.
AssetRef provenance_for_output(const ProvenanceIndex &index,
                               const char *relativePath) noexcept;

/// The identity the source had whose cook wrote the stamp at `stampOsPath`;
/// nil when it had none then, and for a stamp that is not there or cannot be
/// read. The stamp of a cook that made no asset has it too, as a surface's.
AssetGuid cook_stamp_source(const char *stampOsPath) noexcept;

/// Who made a material or prefab that has no sidecar and that no cook stamp
/// lists.
enum class DocumentMaker : std::uint8_t {
  /// Its author, so it gets an identity of its own.
  Author,
  /// Perhaps a cook that has not finished: it is named as the cook of a model
  /// beside it names its own ("<model>.prefab", "<model>.<material>.mat"),
  /// and that cook is running, stopped part way, or made nothing that is
  /// there. Only the stamp such a cook ends with tells the model's from an
  /// author's, so until then it is neither.
  UnfinishedCook,
  /// A cook that finished: the file is as that wrote it, by its mark
  /// (document_mark.h), and the stamp that listed it is not there any more,
  /// as after a checkout that put an older one back.
  FormerCook,
};

/// Who made the document at `relativePath` below `osRoot`, whose stamps
/// `index` holds. It may have been built before a cook that has finished
/// since: what that one made is not its author's either way. Author for any
/// other type of file, and for null. Reads the disk; allocates.
DocumentMaker document_maker(const ProvenanceIndex &index, const char *osRoot,
                             const char *relativePath) noexcept;

/// Whether the cooked output at `relativePath` below `osRoot`, which no stamp
/// of `index` lists, may be of a cook that has not finished
/// (DocumentMaker::UnfinishedCook), whose stamp will say. Not so when every
/// model it is named after has a finished cook, or there is none: then it is
/// what a cook left that nothing tells of any more. False for null. Reads the
/// disk; allocates.
bool output_awaits_cook(const ProvenanceIndex &index, const char *osRoot,
                        const char *relativePath) noexcept;

} // namespace engine::content

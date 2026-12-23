// Declares a model source's contents as its cook recorded them: each mesh
// and primitive the file holds, with the file the cook made of it or why
// it made none, and the model prefab, recorded in the primary output's
// .cookmeta under kSourceContentsKey. The asset packer writes it (only for
// a source holding more than one primitive, so a single-primitive cook's
// record is unchanged) and the editor's import inspector reads it: the
// editor cannot parse a model format itself, so the cook's record is how
// it learns what a file holds, as Unity's model importer lists a file's
// meshes. Names are display text; output paths are relative to the
// .cookmeta's directory with '/' separators, as the cook stamp's are.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/content/asset_type_table.h"

namespace engine::content {

struct AssetCatalog;

/// The .cookmeta member holding the list, and the members of each entry
/// and of the record; the writer and the reader share these.
inline constexpr const char *kSourceContentsKey = "sourceContents";
inline constexpr const char *kSourceContentsOmittedKey =
    "sourceContentsOmitted";
inline constexpr const char *kModelPrefabKey = "modelPrefab";
inline constexpr const char *kSourceEntryMeshKey = "mesh";
inline constexpr const char *kSourceEntryMeshNameKey = "name";
inline constexpr const char *kSourceEntryPrimitiveKey = "primitive";
inline constexpr const char *kSourceEntryMaterialKey = "material";
inline constexpr const char *kSourceEntryOutputKey = "output";
inline constexpr const char *kSourceEntryNotImportedKey = "notImported";

/// Most entries a record lists; the cook counts the rest in
/// kSourceContentsOmittedKey, and a list longer than this is malformed.
/// A model with more primitives than an inspector can usefully list still
/// cooks whole; only its listing stops here.
inline constexpr std::size_t kMaxSourceContentsEntries = 256U;
/// Display names longer than this are cut, with one warning per read.
inline constexpr std::size_t kSourceContentsNameBytes = 64U;
/// Longest output path or reason; a longer one is malformed, since a cut
/// path names a different file.
inline constexpr std::size_t kSourceContentsPathBytes = 260U;

/// One primitive of the source and what the cook made of it.
struct SourceContentsEntry final {
  std::uint32_t mesh = 0U;
  std::uint32_t primitive = 0U;
  char meshName[kSourceContentsNameBytes] = {};
  char material[kSourceContentsNameBytes] = {};
  /// The cooked .mesh, relative to the .cookmeta, by the name its cook gave
  /// it; empty when not imported.
  char output[kSourceContentsPathBytes] = {};
  /// Why the cook made nothing of it; empty when `output` is set.
  char notImported[kSourceContentsPathBytes] = {};
};

/// A primary output's recorded source contents.
struct SourceContents final {
  enum class State : std::uint8_t {
    /// No .cookmeta at the path: the source has not been cooked.
    Missing,
    /// The .cookmeta exists but would not read whole.
    Unreadable,
    /// Read, but its record is not one this build understands.
    Malformed,
    /// Read, with no record: the source holds one primitive, or was
    /// cooked before sources recorded their contents.
    NotRecorded,
    /// Read, with `entries[0..count)` and `modelPrefab` below.
    Valid,
  };
  State state = State::Missing;
  std::uint32_t count = 0U;
  /// Primitives the cook left out of the list (kMaxSourceContentsEntries).
  std::uint32_t omitted = 0U;
  /// The model prefab, relative to the .cookmeta; empty when none.
  char modelPrefab[kSourceContentsPathBytes] = {};
  SourceContentsEntry entries[kMaxSourceContentsEntries] = {};
};

/// Reads the record from the .cookmeta at OS path `cookmetaPath` into
/// `out` (about 150 KB: allocate it, cold path only). A present member of
/// the wrong shape, an entry with both or neither of output and
/// notImported, an over-long path or list, all read as Malformed and
/// leave nothing listed; a missing record is NotRecorded. Returns whether
/// the state is Valid. Main thread or any one thread; allocates only the
/// read buffer.
bool read_source_contents(const char *cookmetaPath,
                          SourceContents *out) noexcept;

/// The local id of the primary output of a source of type `tag`, which its
/// other outputs are named after: that of its cooked suffix, as the cook
/// stamp names it ("prop.mesh" from "prop.gltf" is the sub-asset "mesh"). 0
/// for a type that has none.
std::uint64_t primary_output_local_id(AssetTypeTag tag) noexcept;

/// The OS path of the source at OS path `sourceOsPath`'s primary output:
/// the file a cook of it writes as `<stem><its type's cooked suffix>`,
/// which the catalog records under the source's identity and
/// primary_output_local_id. False, `out` empty, when the
/// source's type is not cooked, it has no readable sidecar, nothing
/// catalogued is its primary yet, or the path does not fit `size`. Cold
/// path: the lookup is linear.
bool find_primary_output_os_path(const AssetCatalog *catalog,
                                 const char *sourceOsPath, char *out,
                                 std::size_t size) noexcept;

/// The record of the model source at OS path `sourceOsPath`: the .cookmeta
/// beside its primary output (find_primary_output_os_path) holds it. Missing when the source
/// has no readable sidecar or nothing catalogued is its primary yet; else
/// as read_source_contents. Cold path: the catalog lookup is linear.
bool read_source_contents_of(const AssetCatalog *catalog,
                             const char *sourceOsPath,
                             SourceContents *out) noexcept;

} // namespace engine::content

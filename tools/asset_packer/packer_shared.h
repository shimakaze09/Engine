// Declares the asset packer's shared cook surface: primitive payloads,
// dependency digests, import settings, incremental cook-stamp bookkeeping,
// glTF mesh extraction/writing, and thumbnail generation.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <cgltf.h>

#include "dependency_graph.h"
#include "engine/content/asset_metadata.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/cook_contract.h"
#include "engine/core/asset_identity.h"
#include "engine/core/mesh_asset.h"

/// Interleaved vertex/index payload extracted from one glTF primitive,
/// laid out as core::mesh_vertex_layout gives for primitive_streams.
struct PrimitiveData final {
  std::vector<float> interleavedVertices{};
  std::vector<std::uint32_t> indices{};
  bool hasUVs = false;
  /// A second UV set (TEXCOORD_1) and vertex colours (COLOR_0, RGBA, an
  /// RGB source with alpha 1).
  bool hasUV1 = false;
  bool hasColor = false;
  bool hasSkin = false;
  /// The runs of `indices` each drawn with one material slot, tiling them;
  /// empty is one section of every index, slot 0.
  std::vector<engine::core::MeshAssetSection> sections{};
};

/// The sections a primitive's mesh holds: its section table's, or 1.
std::uint32_t section_count(const PrimitiveData &data);

/// The interleaved layout's name for `streams`, the stream names in their
/// order: "position_normal" then "_texcoord", "_texcoord1", "_color" and
/// "_joints_weights" for those it carries.
std::string interleaved_layout_name(std::uint32_t streams);

/// Combines `parts`, the primitives of one mesh, into `out`: one vertex
/// buffer in the layout of every stream any part carries (a part without
/// UVs gets zeros there, one without colours white), and one section per
/// part, in order, with `slots[i]` its material slot. A part without
/// indices draws its vertices in order. False, with the reason printed,
/// when some parts are skinned and others not, there are more parts than
/// a mesh holds sections, or `slots` is not one slot per part.
bool combine_primitives(const std::vector<PrimitiveData> &parts,
                        const std::vector<std::uint32_t> &slots,
                        PrimitiveData *out);

/// The core::kMeshStream* bits of a primitive's layout. A skinned one
/// carries texcoord 0 whether or not the source has UVs.
std::uint32_t primitive_streams(const PrimitiveData &data);

/// Interleaved floats per vertex for a primitive's layout: 6 bare, 8 with
/// UVs, 16 skinned, and 2 more for a second UV set and 4 more for colour.
std::size_t primitive_stride_floats(const PrimitiveData &data);

/// One dependency path with its content hash, for cook-stamp comparison;
/// content::kAbsentDependencyHash for a file that is not there.
struct DependencyDigest final {
  std::string path{};
  std::uint64_t hash = 0ULL;
};

/// One manifest-listed cooked output with the content hash recorded when
/// the stamp committed the cook.
struct OutputRecord final {
  /// Where it is now (content::StampedNames::find).
  std::string path{};
  /// For one that was left behind when the rest of its set was renamed
  /// outside the engine, where that rename would have put it; empty for any
  /// other.
  std::string renamedPath{};
  std::uint64_t hash = 0ULL;
  /// Whether it is a document its author may change
  /// (content::cook_output_is_document), so its hash is that of what the
  /// cook made, not its file's.
  bool document = false;
};

/// One document a cook answers for: an output its author may change too
/// (content::cook_output_is_document), so the stamp records what the cook
/// made of it, whatever its file holds.
struct CookedDocument final {
  std::string path{};
  /// Which of the source's documents it is, as its mark says it
  /// (content::document_origin).
  std::uint64_t origin = 0ULL;
  /// The hash of what the cook made of it (content::document_content_hash);
  /// for one it did not make, of what the last cook that did made.
  std::uint64_t hash = 0ULL;
  /// What the file is still to be given, mark included; none when it holds
  /// that already or stays as its author has it.
  std::optional<std::string> text{};
  /// The packer's exit code when `text` cannot be written.
  int writeFailed = 0;
};

/// One document the source makes whose path an asset of its own holds.
struct BlockedDocument final {
  std::string path{};
  /// That asset's identity, nil when its .meta cannot be read.
  engine::core::AssetGuid guid{};
};

/// The files one cook answers for, which its stamp lists.
struct CookOutputs final {
  /// Every output, in the order the stamp lists them.
  std::vector<std::string> paths{};
  /// Those that are documents. Every other output is hashed from its file.
  std::vector<CookedDocument> documents{};
  /// No outputs, but recorded: once the path is free, or holds an asset of
  /// another identity, the source is cooked again.
  std::vector<BlockedDocument> blocked{};
};

/// The source of one cook as it was when the cook began. A cook can take a
/// minute, and whoever renames the source meanwhile takes its .meta along;
/// what the cook writes is that source's all the same.
struct CookSource final {
  /// Borrowed.
  const char *path = nullptr;
  /// The identity its .meta gave it, nil without one.
  engine::core::AssetGuid guid{};
};

/// The stamp schema and importer tool version are the content module's
/// cook contract, shared with the runtime validator; the packer only
/// consumes them.
using engine::content::kCookStampSchema;
using engine::content::kCookToolVersion;
using engine::content::kMaxCookStampLineBytes;

/// Revision of the mesh cook's own logic, folded into the cook key beside
/// the import settings so a behavioural change in extraction, up-axis
/// rotation, normal generation, or scaling recooks an existing tree even
/// though the source bytes and settings are unchanged. Bump on any such
/// change; kCookToolVersion covers output format changes. Revision 4
/// writes the version-3 .cookmeta (cook_contract.h), which no loader
/// reads: a bump here recooks every mesh once, where a tool-version bump
/// would also have the runtime refuse each one until then.
inline constexpr const char *kMeshCookLogicRevision = "mesh-cook-logic-4";

/// Revision of what a cook under importAllPrimitives writes beside the
/// meshes, the model prefab, fed into the key of those cooks alone. Bump
/// on a change to the prefab's content.
inline constexpr char kAllPrimitivesOutputRevision[] = "model-prefab-2";

/// Revision of what a cook under primitivesAsSections makes of a source:
/// which primitives share a mesh, their sections' slots, the material
/// sub-assets, and the prefab entity naming each mesh and its slots'
/// materials. Fed into the key of those cooks alone; bump on a change to
/// any of them.
inline constexpr char kSectionsOutputRevision[] = "mesh-sections-3";

#ifndef ENGINE_COOK_PLATFORM
#define ENGINE_COOK_PLATFORM "Unknown"
#endif

/// The build's target platform: the shader cook's default tag, since the
/// profiles it compiles depend on the target and its outputs live in the
/// build tree, never in a committed file.
inline constexpr const char *kCookPlatformTag = ENGINE_COOK_PLATFORM;

/// The asset cook's default tag. A mesh, skeleton or clip cooks to the
/// same bytes for every target, and those outputs and their stamps are
/// committed beside their sources, so the host that ran the cook must not
/// enter its key: a cook on Windows would otherwise rewrite every stamp a
/// Linux cook committed, and the next Linux cook flip them back. Unity
/// and Godot keep imports out of version control per machine, and
/// Unreal keys derived data by a target chosen explicitly, never by the
/// host. An explicit --platform still keys a target-specific cook.
inline constexpr const char *kAssetCookPlatformTag = "Any";

/// The packer's name for the one shared definition in content. Authored
/// in the source's ".meta" sidecar, never invented here.
using ImportSettings = engine::content::MeshImportSettings;

/// Runs the one-off identity migration over a tree: every authored
/// asset and folder without a ".meta" sidecar gets one, carrying a mesh
/// source's settings over from the cooked record that used to hold them.
/// Never rewrites a sidecar that already exists. Non-zero on any failure.
int run_init_meta(int argc, char **argv);

namespace engine::tools {
struct RecordedDocuments;
struct SourceContentsRecord;
} // namespace engine::tools

/// Runs `asset_packer <source> <output> [flags]`: cooks one source through
/// the importer that claims its type and certifies the outputs with a cook
/// stamp. argv[0] is the program; the exit status is the command line's.
/// The rename half of --move runs it in process for the renamed source,
/// with `renamed` what the old name's stamp records of the documents it
/// carried to the new one, which has no stamp yet; null reads the
/// output's own.
int run_cook(int argc, char **argv,
             const engine::tools::RecordedDocuments *renamed = nullptr);

/// Whether the file exists and is readable.
bool file_exists(const char *path);
/// Writes a text buffer to a file; false on IO failure.
bool write_text_file(const char *path, const char *text, std::size_t textSize);
/// FNV-1a hash of the file's bytes; ok reports read success.
std::uint64_t hash_file_contents(const char *path, bool *ok);
/// Creates the directory (and parents) when missing.
bool ensure_directory_exists(const char *dirPath);
/// Deterministic 64-bit asset id from a canonicalized path.
std::uint64_t hash_path_to_asset_id(const char *path);

/// Hashes every dependency's content into sorted digests.
bool build_dependency_digests(const std::vector<std::string> &dependencyPaths,
                              std::vector<DependencyDigest> *outDigests);
/// Order-independent hash of the import settings block.
std::uint64_t hash_import_settings(const ImportSettings &settings);
/// Folds a cook-logic revision into a settings hash to form the key the
/// stamp records as IMPORT_HASH: the same settings under a different
/// revision yield a different key, so should_repack recooks after a
/// logic change. A null revision leaves the hash unchanged.
std::uint64_t cook_settings_key(std::uint64_t importSettingsHash,
                                const char *logicRevision);
/// How a cook record beside `outputPath` (its stamp or .cookmeta) names
/// `path`: relative to the output's directory with `/` separators, or,
/// for a file on another volume, which has no relative form, by its
/// normalized absolute path. Empty when neither can be formed.
std::string cook_record_path(const char *outputPath, const std::string &path);
/// The file a cook record beside `outputPath` names as `recorded`: joined
/// under the output's directory, an absolute one as it is.
std::string stamp_joined_path(const char *outputPath,
                              const std::string &recorded);
/// One absolute, lexically normalized, `/`-separated spelling of an OS
/// path, so two invocations naming the same file compare equal whatever
/// form each used.
std::string normalized_os_path(const std::string &path);
/// Whether two normalized paths name one file: they are equal, or differ in
/// letter case alone on a file system that folds it, which is asked how it
/// folds a letter outside ASCII.
bool names_same_file(const std::string &a, const std::string &b);
/// Appends the line "<key> <value> <path>" to `record`, the text of a cook
/// record beside `outputPath`, with `path`, an output or a blocked
/// document, relative to the record's directory. False, said on stderr,
/// when the path lies outside that directory or the line would be longer
/// than kMaxCookStampLineBytes.
bool append_record_line(std::string *record, const char *outputPath,
                        const char *key, const std::string &value,
                        const std::string &path);
/// Sorts digests by path for deterministic stamp layout.
void sort_dependency_digests(std::vector<DependencyDigest> &digests);
/// The stem the names of what `source` cooks to start with. It is that of
/// the primary output `outputPath` while the stamp beside it records it under
/// its own stem as an asset of the source, whatever the source is called by
/// now: after a rename outside the engine the output and what lies beside it
/// stay what references know them as. Else it is the source's stem, when the
/// output is named after that. "" for any other, a second cook of the source
/// under another name: its assets are the ones named after it, and no two
/// files can have the same identity.
std::string cooked_outputs_stem(const CookSource &source,
                                const char *outputPath);
/// The sub-asset local id of `outputPath`, an output of a cook whose outputs
/// are named after `stem` (cooked_outputs_stem): content::asset_local_id of
/// the rest of its name (content::cooked_sub_name). False, with nothing
/// written, for one not named that way, which has no local id, as none has
/// under an empty stem. The cook stamp records exactly this id, and the
/// catalog reads it from there.
bool cooked_output_local_id(const std::string &stem,
                            const std::string &outputPath,
                            std::uint64_t *outLocalId);
/// Writes the cook stamp recording source/settings hashes, dependency
/// digests, and the output manifest hashed from the committed files, a
/// document's hash as `outputs` gives it, then the blocked documents.
/// An output that cannot be read, or a document that is not there, fails
/// the write, so the stamp never certifies a set that is not whole.
/// Schema 4 records every dependency and output path relative to the
/// stamp's directory; an output outside it, or a line that would not fit
/// kMaxCookStampLineBytes, refuses the stamp instead of truncating.
/// Writes the cook's commit marker. `source` is the asset that was
/// cooked, null for a cook of none (a shader manifest): the stamp records
/// its GUID and, for each output that is a runtime asset form, the local
/// id naming that output among the source's several. That is the
/// provenance the catalog reads, so a cooked file's producer is a fact the
/// cook recorded rather than a guess from its filename — which is
/// ambiguous the moment a tree holds both "hero.gltf" and "hero.glb", or
/// both "hero.gltf" and "hero.walk.gltf". The source is not looked at
/// again, so it may be gone by now.
bool write_cook_stamp(const char *outputPath, const CookSource *source,
                      std::uint64_t sourceHash,
                      const std::vector<DependencyDigest> &dependencies,
                      std::uint64_t importSettingsHash, const char *platformTag,
                      const CookOutputs &outputs);
/// Reads the stamp of `outputPath`: its source hash, its dependencies and
/// outputs as paths joined under the stamp's directory, and, for each
/// non-null pointer, its settings key, tool version, platform tag and
/// schema, each 0 or empty when the stamp has no such line. An output's path
/// is where it is now, after a rename of the set outside the engine
/// (content::StampedNames::find); one whose place an asset of its own has by
/// now is left out. False for a stamp that is absent, of another schema, or
/// corrupt.
bool read_cook_stamp(const char *outputPath, std::uint64_t *outSourceHash,
                     std::vector<DependencyDigest> *outDependencies,
                     std::uint64_t *outImportSettingsHash,
                     std::uint32_t *outToolVersion,
                     std::vector<OutputRecord> *outOutputs,
                     std::string *outPlatformTag, std::uint32_t *outSchema);
/// The text of the stamp of `outputPath` as the stamp of `toOutputPath`
/// records it, for a move: each dependency line names the file
/// `relocate` gives for the one it names (the path it has after the move,
/// or the same path when it stays), as a stamp in the new folder records
/// it; every other line is kept, since a stamp's outputs move with it.
/// The hashes are kept, so the moved stamp certifies the same cook. False
/// when the stamp cannot be read or a dependency cannot be recorded there.
bool relocate_cook_stamp(
    const char *outputPath, const char *toOutputPath,
    const std::function<std::string(const std::string &)> &relocate,
    std::string *outText);
/// True when the output must be recooked: stamp missing, legacy, without
/// an output manifest, or stale hashes, a platform-tag mismatch, outputs
/// renamed since (content::StampedNames), a manifest-listed output
/// missing, or (with verifyOutputHashes) one whose bytes changed, unless it
/// is a document, which is its author's to change.
bool should_repack(const char *outputPath, std::uint64_t sourceHash,
                   const std::vector<DependencyDigest> &dependencies,
                   std::uint64_t importSettingsHash, const char *platformTag,
                   bool verifyOutputHashes = false);
/// Reads from the stamp of `outputPath` the local id that names that output
/// among its source's assets; false when the stamp records it as none.
bool recorded_local_id(const char *outputPath, std::uint64_t *localId);
/// Whether the stamp of `outputPath` records `source`, the identity its
/// source has now. It does not for a source that was cooked before it had
/// one, or that has another since, as a copy whose sidecar was made anew: the
/// catalog knows what is cooked by the identity in its stamp, so that source
/// is cooked again whatever else is as it was. True for a nil `source`, one
/// without an identity: the one recorded is the best there is.
bool stamp_names_source(const char *outputPath,
                        const engine::core::AssetGuid &source);
/// Whether the output `record` lists is there and, with `verifyHash`, holds
/// the bytes the stamp records, which a document need not.
bool output_is_current(const OutputRecord &record, bool verifyHash);
/// Whether every output the stamp of `outputPath` lists, documents aside,
/// is there and holds the bytes the stamp records; false when the stamp
/// cannot be read. Reads each of them whole.
bool stamped_outputs_hold(const char *outputPath);
/// Whether the tag is a valid single-token platform name for the stamp.
bool is_valid_platform_tag(const char *platformTag);
/// Deletes previous-manifest outputs the current cook no longer
/// produces (renamed/removed clips, hull-less recooks); a failed
/// deletion returns false and must block the new stamp. One whose name
/// changed in letter case alone, where that names the same file, takes the
/// new spelling instead. Of a set renamed outside the engine
/// (content::StampedNames) those go that still hold what the stamp records.
/// A document is left alone: it may be its author's by now
/// (retire_documents in cooked_documents.h).
/// Only schema-4 manifests are retired, only inside the stamp's
/// directory and only regular files; a legacy manifest is left alone and
/// an escaping or non-file entry blocks.
bool remove_stale_outputs(const char *outputPath,
                          const std::vector<std::string> &currentOutputs);
/// Deletes the cooked output at `path`, which its source no longer makes,
/// saying so on stdout; one already gone is as good. False, with the reason
/// on stderr, when it is no regular file or cannot be deleted.
bool remove_stale_output(const std::string &path);
/// Gives the file of the output now named `to` that spelling, where it had
/// `from`, another name for the same file (names_same_file): the name the
/// stamp records is then the one a file system that tells letter cases
/// apart finds. False, with the reason on stderr, when it cannot be renamed.
bool respell_output(const std::string &from, const std::string &to);
/// Ends a rename that was made outside the engine, before the cook of
/// `outputPath`: gives each output that was left behind
/// (OutputRecord::renamedPath) the name the rest of its set has, saying so on
/// stdout, so that the cook finds a material its author changed, and leaves
/// none under the old name. One whose new name is taken stays, as does a file
/// that is no document and has not the bytes the stamp records, so is not the
/// set's. False, with the reason on stderr, when one cannot be renamed.
bool bring_left_behind(const char *outputPath);
/// Deletes same-base cooked sidecars that no cook stamp's manifest and no
/// sibling .mesh accounts for.
bool sweep_orphan_outputs(const char *outputPath);

/// Rotates positions and normals from the declared source up axis
/// (0 = X-up, 2 = Z-up) into engine Y-up; 1 and unknown values no-op.
/// Proper rotations only, so triangle winding is preserved.
void apply_up_axis_to_primitive(PrimitiveData *data, int upAxis);
/// Recomputes per-vertex normals as area-weighted face-normal averages
/// over the primitive's triangles.
void generate_normals_for_primitive(PrimitiveData *data);
/// Uniform scale applied in place to an extracted primitive.
void apply_scale_to_primitive(PrimitiveData *data, float scaleFactor);
/// Extracts one glTF primitive into interleaved vertices and indices.
/// Extracts the primitive's vertices, in the layout of every stream it
/// carries for each vertex (TEXCOORD_0, TEXCOORD_1, COLOR_0), and its
/// indices. When jointRemap is non-null and the primitive carries JOINTS_0
/// and WEIGHTS_0, it cooks the skinned layout with joint indices remapped
/// to the reordered skeleton. allowMissingNormals accepts sources without a
/// NORMAL accessor, leaving zeroed normals for the caller to generate.
bool extract_primitive(const cgltf_primitive *primitive, PrimitiveData *outData,
                       const std::vector<std::uint32_t> *jointRemap = nullptr,
                       bool allowMissingNormals = false);
/// Writes the cooked .mesh file: v1 to v3 when one of them holds the
/// primitive's streams, else v4 of one section (core::mesh_file_version).
bool write_mesh_file(const char *outputPath, const PrimitiveData &data);
/// Writes the .cookmeta metadata sidecar; with `contents`, the primary
/// output's, recording what the cook made of every primitive of the
/// source (engine/content/source_contents.h).
bool write_metadata_file(
    const char *inputPath, const char *outputPath, const PrimitiveData &data,
    std::uint64_t sourceHash, const std::vector<DependencyDigest> &dependencies,
    const ImportSettings &importSettings,
    const engine::tools::SourceContentsRecord *contents = nullptr);
/// Cooks and writes the collision convex hull beside the mesh. True when
/// the sidecar was written OR the geometry structurally has no hull
/// (too few vertices, degenerate); false only on a write failure, which
/// must block the cook-stamp commit marker.
bool cook_and_write_convex_hull(const char *outputPath,
                                const PrimitiveData &data);
/// Resolves a glTF image URI relative to the input file.
bool resolve_image_path(const char *inputPath, const char *imageUri,
                        char *outPath, std::size_t outPathSize);
/// Collects the glTF's external dependencies (buffers, images) into the
/// dependency graph and digest list, those that are not there included.
bool extract_gltf_dependencies(const cgltf_data *data, const char *inputPath,
                               std::uint64_t meshAssetId,
                               engine::tools::DependencyGraph *graph,
                               std::vector<DependencyDigest> *autoDepDigests);

/// Thumbnail output path beside the cooked asset (.thumbnails/<name>.png).
/// False when the destination would not fit the buffer — the
/// path is never silently redirected to the working directory; outThumb
/// is cleared on failure.
bool build_thumbnail_path(const char *outputPath, char *thumbPath,
                          std::size_t thumbPathSize) noexcept;
/// Checksum sidecar path for a thumbnail (".../foo.png" ->
/// false on truncation with the buffer cleared.
/// ".../foo.checksum"), shared so the cook manifest can list it.
bool build_thumbnail_checksum_path(const char *thumbPath, char *checksumPath,
                                   std::size_t size) noexcept;
/// Deletes a cooked asset's thumbnail and checksum sidecar (paths built by
/// the helpers below) so a failed regeneration cannot leave a previous
/// generation's thumbnail to be certified into the fresh cook stamp.
/// Absent files count as retired; false only when a present
/// file cannot be removed.
bool retire_stale_thumbnail(const char *thumbPath, const char *checksumPath);
/// Renders/copies a texture asset thumbnail; skipped when up to date.
bool generate_texture_thumbnail(const char *inputPath,
                                const char *outputPath) noexcept;
/// Rasterizes a mesh thumbnail; skipped only when both the source bytes
/// and the import-settings hash match the stored sidecar, so a settings
/// change (scale, mesh/primitive index) regenerates it.
bool generate_mesh_thumbnail(const char *inputPath, const char *outputPath,
                             const PrimitiveData &data,
                             std::uint64_t importSettingsHash);

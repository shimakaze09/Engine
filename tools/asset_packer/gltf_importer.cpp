// Implements the glTF mesh importer: a .gltf or .glb source cooks to one
// .mesh (the primitive its import settings select, or under
// primitivesAsSections every primitive of the selected glTF mesh, a
// section each, and each glTF material it uses as a material sub-asset)
// with its .cookmeta, convex hull and thumbnail, and under
// importAllPrimitives the rest of the source likewise as sub-assets
// beside it and a model prefab of its node hierarchy, plus a .skel and
// one .anim per clip when the source is skinned. The primary's .cookmeta
// records what became of each primitive of a source that holds more than
// one.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <cgltf.h>

#include "anim_cook.h"
#include "animation_import.h"
#include "dependency_graph.h"
#include "gltf_material_cook.h"
#include "importer.h"
#include "model_prefab.h"
#include "packer_shared.h"
#include "skeleton_import.h"
#include "source_contents_record.h"

namespace engine::tools {
namespace {

/// A .mesh holds one primitive, so unless importAllPrimitives cooks the
/// rest as sub-assets, a cook takes one mesh's one primitive and nothing
/// else of the file. Says so, naming what it leaves behind and how to
/// choose another or take them all, and says when a requested primitive
/// index is out of range and the first is cooked instead, so no part of a
/// model goes missing without a word -- Unreal's importer reports what it
/// skipped in the same way. At most kListed parts are named; the rest are
/// counted.
void report_uncooked_primitives(const cgltf_data &data,
                                const ImportSettings &requested,
                                cgltf_size meshIdx, cgltf_size primIdx,
                                const char *inputPath) noexcept {
  if ((static_cast<cgltf_size>(requested.meshIndex) == meshIdx) &&
      (static_cast<cgltf_size>(requested.primitiveIndex) != primIdx)) {
    std::fprintf(
        stderr,
        "warning: importSettings.primitiveIndex %d is out of range "
        "(mesh %zu holds %zu primitives); primitive %zu is cooked\n",
        requested.primitiveIndex, static_cast<std::size_t>(meshIdx),
        static_cast<std::size_t>(data.meshes[meshIdx].primitives_count),
        static_cast<std::size_t>(primIdx));
  }

  std::size_t total = 0U;
  for (cgltf_size m = 0U; m < data.meshes_count; ++m) {
    total += static_cast<std::size_t>(data.meshes[m].primitives_count);
  }
  // Importing them all leaves none out; cook_other_primitives names any
  // it cannot cook.
  if ((total <= 1U) || requested.importAllPrimitives) {
    return;
  }
  std::fprintf(stderr,
               "warning: %s holds %zu meshes with %zu primitives; a .mesh "
               "holds one, so mesh %zu primitive %zu is cooked and the other "
               "%zu are not imported (choose one with importSettings.meshIndex "
               "and primitiveIndex in %s.meta, or cook them all with "
               "importSettings.importAllPrimitives):\n",
               inputPath, static_cast<std::size_t>(data.meshes_count), total,
               static_cast<std::size_t>(meshIdx),
               static_cast<std::size_t>(primIdx), total - 1U, inputPath);
  constexpr std::size_t kListed = 16U;
  std::size_t listed = 0U;
  for (cgltf_size m = 0U; m < data.meshes_count; ++m) {
    const cgltf_mesh &mesh = data.meshes[m];
    for (cgltf_size p = 0U; p < mesh.primitives_count; ++p) {
      if ((m == meshIdx) && (p == primIdx)) {
        continue;
      }
      if (listed == kListed) {
        std::fprintf(stderr, "  ... and %zu more\n", total - 1U - kListed);
        return;
      }
      const cgltf_material *material = mesh.primitives[p].material;
      std::fprintf(
          stderr,
          "  not imported: mesh %zu '%s' primitive %zu (material '%s')\n",
          static_cast<std::size_t>(m), (mesh.name != nullptr) ? mesh.name : "",
          static_cast<std::size_t>(p),
          ((material != nullptr) && (material->name != nullptr))
              ? material->name
              : "");
      ++listed;
    }
  }
}

/// Under primitivesAsSections a .mesh holds one glTF mesh, so unless
/// importAllPrimitives cooks the rest as sub-assets, a cook takes the
/// selected mesh and nothing else of the file. Says so as
/// report_uncooked_primitives does, naming each mesh left out.
void report_uncooked_meshes(const cgltf_data &data,
                            const ImportSettings &requested, cgltf_size meshIdx,
                            const char *inputPath) noexcept {
  if ((data.meshes_count <= 1U) || requested.importAllPrimitives) {
    return;
  }
  std::fprintf(stderr,
               "warning: %s holds %zu meshes; a .mesh of sections holds one, "
               "so mesh %zu is cooked and the other %zu are not imported "
               "(choose one with importSettings.meshIndex in %s.meta, or cook "
               "them all with importSettings.importAllPrimitives):\n",
               inputPath, static_cast<std::size_t>(data.meshes_count),
               static_cast<std::size_t>(meshIdx),
               static_cast<std::size_t>(data.meshes_count) - 1U, inputPath);
  constexpr std::size_t kListed = 16U;
  std::size_t listed = 0U;
  for (cgltf_size m = 0U; m < data.meshes_count; ++m) {
    if (m == meshIdx) {
      continue;
    }
    if (listed == kListed) {
      std::fprintf(stderr, "  ... and %zu more\n",
                   static_cast<std::size_t>(data.meshes_count) - 1U - kListed);
      return;
    }
    std::fprintf(stderr, "  not imported: mesh %zu '%s' (%zu primitives)\n",
                 static_cast<std::size_t>(m),
                 (data.meshes[m].name != nullptr) ? data.meshes[m].name : "",
                 static_cast<std::size_t>(data.meshes[m].primitives_count));
    ++listed;
  }
}

/// Says what of the file a cook leaves out: a requested mesh out of range
/// and the first cooked instead, then what report_uncooked_meshes or
/// report_uncooked_primitives says for the settings.
void report_uncooked(const cgltf_data &data, const ImportSettings &requested,
                     cgltf_size meshIdx, cgltf_size primIdx,
                     const char *inputPath) noexcept {
  if (static_cast<cgltf_size>(requested.meshIndex) != meshIdx) {
    std::fprintf(stderr,
                 "warning: importSettings.meshIndex %d is out of range (%s "
                 "holds %zu meshes); mesh %zu is cooked\n",
                 requested.meshIndex, inputPath,
                 static_cast<std::size_t>(data.meshes_count),
                 static_cast<std::size_t>(meshIdx));
  }
  if (requested.primitivesAsSections) {
    report_uncooked_meshes(data, requested, meshIdx, inputPath);
  } else {
    report_uncooked_primitives(data, requested, meshIdx, primIdx, inputPath);
  }
}

/// Human-readable name for a cgltf result in a diagnostic; a fixed
/// placeholder for any result the enumeration adds later.
const char *cgltf_result_name(cgltf_result result) {
  switch (result) {
  case cgltf_result_success:
    return "success";
  case cgltf_result_data_too_short:
    return "data too short";
  case cgltf_result_unknown_format:
    return "unknown format";
  case cgltf_result_invalid_json:
    return "invalid json";
  case cgltf_result_invalid_gltf:
    return "invalid gltf";
  case cgltf_result_invalid_options:
    return "invalid options";
  case cgltf_result_file_not_found:
    return "file not found";
  case cgltf_result_io_error:
    return "io error";
  case cgltf_result_out_of_memory:
    return "out of memory";
  case cgltf_result_legacy_gltf:
    return "legacy gltf";
  default:
    return "unrecognized result";
  }
}

/// Says which buffer of `data`, read from `inputPath`, could not be loaded:
/// a .gltf copied without the .bin beside it is only fixed by an author who
/// knows that file's name. cgltf loads the buffers in order and stops at the
/// first it cannot.
void report_unloaded_buffer(const cgltf_data &data, cgltf_result result,
                            const char *inputPath) {
  std::string name("its buffer");
  for (cgltf_size i = 0U; i < data.buffers_count; ++i) {
    const cgltf_buffer &buffer = data.buffers[i];
    if ((buffer.data != nullptr) || (buffer.uri == nullptr)) {
      continue;
    }
    // One written into the document as base64 has no name.
    if (std::strncmp(buffer.uri, "data:", 5U) != 0) {
      name = buffer.uri;
      name.resize(cgltf_decode_uri(name.data()));
    }
    break;
  }
  std::fprintf(stderr, "error: the model cannot load %s (%s): %s\n",
               name.c_str(), cgltf_result_name(result), inputPath);
}

/// Strips the mesh output's extension so cooked skeletal assets land
/// beside it ("chars/hero.mesh" -> "chars/hero").
std::string cooked_output_base(const char *outputPath) {
  std::string base(outputPath);
  const std::size_t separator = base.find_last_of("/\\");
  const std::size_t dot = base.rfind('.');
  if ((dot != std::string::npos) &&
      ((separator == std::string::npos) || (dot > separator))) {
    base.resize(dot);
  }
  return base;
}

/// Cooks skin 0 and every animation into "<base>.skel" and
/// "<base>.<clip>.anim" beside the mesh output, filling outJointRemap for
/// skinned vertex extraction and appending every committed path to
/// outCookedPaths for the stamp's output manifest; returns 0
/// on success or the packer exit code (14 skeleton, 15 animation).
int cook_skeletal_assets(const cgltf_data *data, const char *outputPath,
                         std::vector<std::uint32_t> *outJointRemap,
                         std::vector<std::string> *outCookedPaths) {
  Skeleton skeleton{};
  SkeletonImportResult skeletonResult = SkeletonImportResult::Ok;
  if (!parse_gltf_skeleton(data, 0U, &skeleton, &skeletonResult)) {
    std::fprintf(stderr, "error: failed to import glTF skin: %s\n",
                 skeleton_import_result_message(skeletonResult));
    return 14;
  }

  std::vector<std::uint32_t> &jointRemap = *outJointRemap;
  if (!reorder_skeleton_parent_first(&skeleton, &jointRemap)) {
    std::fprintf(stderr, "error: skeleton parent links form a cycle\n");
    return 14;
  }

  const std::string base = cooked_output_base(outputPath);
  const std::string skeletonPath = base + ".skel";
  if (!write_skeleton_asset(skeletonPath.c_str(), skeleton)) {
    std::fprintf(stderr, "error: failed to write cooked skeleton: %s\n",
                 skeletonPath.c_str());
    return 14;
  }
  std::printf("cooked skeleton: %s (%zu joints)\n", skeletonPath.c_str(),
              skeleton.joints.size());
  outCookedPaths->push_back(skeletonPath);

  std::unordered_set<std::string> usedClipNames{};
  for (std::size_t animIndex = 0U; animIndex < data->animations_count;
       ++animIndex) {
    AnimClip clip{};
    AnimationImportResult animationResult = AnimationImportResult::Ok;
    if (!parse_gltf_animation(data, animIndex, 0U, &clip, &animationResult)) {
      std::fprintf(stderr, "error: failed to import glTF animation %zu: %s\n",
                   animIndex, animation_import_result_message(animationResult));
      return 15;
    }
    std::string clipName{};
    if (!derive_unique_clip_name(clip.name, animIndex, &usedClipNames,
                                 &clipName)) {
      std::fprintf(stderr,
                   "error: animation %zu (\"%s\") sanitizes to \"%s\", "
                   "colliding with an earlier clip's cooked output name\n",
                   animIndex, clip.name.c_str(), clipName.c_str());
      return 15;
    }
    const std::string clipPath = base + "." + clipName + ".anim";
    if (!write_anim_clip_asset(clipPath.c_str(), clip, jointRemap)) {
      std::fprintf(stderr, "error: failed to write cooked animation: %s\n",
                   clipPath.c_str());
      return 15;
    }
    std::printf("cooked animation: %s (%zu tracks, %.3fs)\n", clipPath.c_str(),
                clip.tracks.size(), static_cast<double>(clip.durationSeconds));
    outCookedPaths->push_back(clipPath);
  }
  return 0;
}

/// Records a failed cook's exit code; the cook has explained it on stderr.
CookResult failed(CookResult *result, int exitCode) {
  result->exitCode = exitCode;
  return std::move(*result);
}

std::uint64_t
hash_mesh_settings(const content::ResolvedImportSettings &settings) {
  return hash_import_settings(settings.mesh);
}

/// A glTF's external buffers and images, so a change to one recooks, and so
/// does one that comes to be there: the stamp's dependency lines are where the
/// relationship persists. A source that will not parse adds nothing; its cook
/// reports the failure.
void discover_gltf_dependencies(
    const DependencyQuery &query,
    std::vector<DependencyDigest> *outDependencies) {
  const char *inputPath = query.inputPath;
  const std::uint64_t assetId = query.assetId;
  if (assetId == 0ULL) {
    return;
  }
  cgltf_options options{};
  cgltf_data *data = nullptr;
  if ((cgltf_parse_file(&options, inputPath, &data) == cgltf_result_success) &&
      (data != nullptr)) {
    DependencyGraph graph{};
    std::vector<DependencyDigest> discovered{};
    static_cast<void>(extract_gltf_dependencies(data, inputPath, assetId,
                                                &graph, &discovered));
    for (const DependencyDigest &dependency : discovered) {
      bool tracked = false;
      for (const DependencyDigest &existing : *outDependencies) {
        tracked = tracked || (existing.path == dependency.path);
      }
      if (!tracked) {
        outDependencies->push_back(dependency);
      }
    }
  }
  if (data != nullptr) {
    cgltf_free(data);
  }
}

/// What every primitive cooked from one source shares.
struct PrimitiveCook final {
  const char *inputPath = nullptr;
  std::uint64_t sourceHash = 0ULL;
  const std::vector<DependencyDigest> *dependencies = nullptr;
  std::uint64_t settingsKey = 0ULL;
  /// The skeleton's joint order, or null for a source with no skin.
  const std::vector<std::uint32_t> *jointRemap = nullptr;
  const ImportSettings *settings = nullptr;
};

/// The exit code cook_primitive returns for a primitive it cannot read
/// (not triangles, malformed, or skinned under an axis conversion), as
/// distinct from a write that failed.
constexpr int kPrimitiveUnreadable = 5;

/// Reads one primitive into `out` as the source holds it. Returns 0, or
/// kPrimitiveUnreadable after explaining on stderr why it cannot cook.
int read_primitive(const PrimitiveCook &cook, const cgltf_primitive &primitive,
                   PrimitiveData *out) {
  const ImportSettings &settings = *cook.settings;
  if (!extract_primitive(&primitive, out, cook.jointRemap,
                         settings.generateNormals)) {
    return kPrimitiveUnreadable;
  }
  if (out->hasSkin && (settings.upAxis != 1)) {
    // The skeleton's inverse binds are not rotated with the mesh, so an
    // axis conversion would desync the two; reject rather than desync.
    std::fprintf(stderr, "error: upAxis conversion is unsupported for skinned "
                         "meshes — re-export the source Y-up\n");
    return kPrimitiveUnreadable;
  }
  return 0;
}

/// Converts `outData` as the import settings say and cooks it into
/// `outputPath` with its .cookmeta, convex hull and thumbnail, appending
/// each committed file to `outputs`. `recorded` is what its .cookmeta
/// says was cooked. Returns 0, or the packer's exit code after explaining
/// the failure on stderr.
int write_primitive_outputs(const PrimitiveCook &cook, const char *outputPath,
                            const ImportSettings &recorded,
                            std::vector<std::string> *outputs,
                            PrimitiveData *outData) {
  const ImportSettings &settings = *cook.settings;
  PrimitiveData &primitiveData = *outData;
  apply_up_axis_to_primitive(&primitiveData, settings.upAxis);
  if (settings.generateNormals) {
    generate_normals_for_primitive(&primitiveData);
  }
  apply_scale_to_primitive(&primitiveData, settings.scaleFactor);

  if (!write_mesh_file(outputPath, primitiveData)) {
    return 6;
  }
  outputs->emplace_back(outputPath);

  if (!write_metadata_file(cook.inputPath, outputPath, primitiveData,
                           cook.sourceHash, *cook.dependencies, recorded)) {
    std::fprintf(stderr, "error: failed to write metadata sidecar\n");
    return 12;
  }
  outputs->push_back(std::string(outputPath) + ".cookmeta");

  // Hull-less geometry reports success; only a write failure blocks the
  // stamp so a broken sidecar can never be certified complete.
  if (!cook_and_write_convex_hull(outputPath, primitiveData)) {
    std::fprintf(stderr, "error: failed to write convex hull sidecar\n");
    return 17;
  }
  const std::string hullPath = std::string(outputPath) + ".hull";
  if (file_exists(hullPath.c_str())) {
    outputs->push_back(hullPath);
  }

  // The builders are fallible — an overlong destination refuses
  // instead of redirecting into the working directory. With no buildable
  // path there is nothing to retire or certify.
  char thumbPath[512] = {};
  char thumbChecksumPath[512] = {};
  const bool thumbPathsOk =
      build_thumbnail_path(outputPath, thumbPath, sizeof(thumbPath)) &&
      build_thumbnail_checksum_path(thumbPath, thumbChecksumPath,
                                    sizeof(thumbChecksumPath));
  if (!thumbPathsOk ||
      !generate_mesh_thumbnail(cook.inputPath, outputPath, primitiveData,
                               cook.settingsKey)) {
    std::fprintf(stderr, "warning: mesh thumbnail generation failed: %s\n",
                 outputPath);
    // A failed regeneration must not leave the previous generation's
    // thumbnail behind for the fresh stamp to certify as current; a stale
    // file that cannot be retired blocks the stamp entirely.
    if (thumbPathsOk && !retire_stale_thumbnail(thumbPath, thumbChecksumPath)) {
      return 20;
    }
  }
  if (thumbPathsOk && file_exists(thumbPath)) {
    outputs->emplace_back(thumbPath);
    if (file_exists(thumbChecksumPath)) {
      outputs->emplace_back(thumbChecksumPath);
    }
  }
  return 0;
}

/// Cooks one primitive into `outputPath` as write_primitive_outputs does,
/// leaving it in `outData`. `recorded` is what its .cookmeta says was
/// cooked: the primitive's own mesh and primitive index.
int cook_primitive(const PrimitiveCook &cook, const cgltf_primitive &primitive,
                   const char *outputPath, const ImportSettings &recorded,
                   std::vector<std::string> *outputs, PrimitiveData *outData) {
  const int readExitCode = read_primitive(cook, primitive, outData);
  return (readExitCode != 0)
             ? readExitCode
             : write_primitive_outputs(cook, outputPath, recorded, outputs,
                                       outData);
}

/// What cooking a glTF's meshes shares.
struct ModelCook final {
  const PrimitiveCook *cook = nullptr;
  const cgltf_data *data = nullptr;
  std::vector<std::string> *outputs = nullptr;
  /// Writes the materials and the model prefab, whose files join `outputs`.
  DocumentWriter *documents = nullptr;
  /// Every primitive cooked, with the file it went into; the primary's
  /// first.
  std::vector<CookedPrimitive> *cooked = nullptr;
  SourceContentsRecord *record = nullptr;
  /// Every glTF material cooked as a material sub-asset.
  std::vector<CookedMaterial> *materials = nullptr;
};

/// The readable primitives of one glTF mesh, each with its section's
/// material slot.
struct MeshParts final {
  std::vector<PrimitiveData> parts{};
  std::vector<std::uint32_t> slots{};
  /// Each part's primitive index in the mesh.
  std::vector<std::size_t> primitives{};
  /// The mesh's distinct materials in the order they first appear; a
  /// material's index here is its slot.
  std::vector<const cgltf_material *> materials{};
};

/// The name a diagnostic gives glTF mesh `m`.
const char *mesh_label(const cgltf_data &data, std::size_t m) {
  return (data.meshes[m].name != nullptr) ? data.meshes[m].name : "";
}

/// Reads every primitive of glTF mesh `m` into `out`. One that cannot be
/// read is named on stderr and in the record as not imported, and the
/// rest still cook.
void read_mesh_parts(const ModelCook &model, std::size_t m, MeshParts *out) {
  const cgltf_mesh &mesh = model.data->meshes[m];
  for (cgltf_size p = 0U; p < mesh.primitives_count; ++p) {
    PrimitiveData part{};
    if (read_primitive(*model.cook, mesh.primitives[p], &part) != 0) {
      std::fprintf(stderr,
                   "warning: not imported: mesh %zu '%s' primitive %zu: it "
                   "cannot be cooked (see the error above)\n",
                   m, mesh_label(*model.data, m), static_cast<std::size_t>(p));
      mark_not_imported(model.record, m, p,
                        "it cannot be cooked (the cook log says why)");
      continue;
    }
    const cgltf_material *material = mesh.primitives[p].material;
    std::uint32_t slot = 0U;
    while ((slot < out->materials.size()) &&
           (out->materials[slot] != material)) {
      ++slot;
    }
    if (slot == out->materials.size()) {
      out->materials.push_back(material);
    }
    out->parts.push_back(std::move(part));
    out->slots.push_back(slot);
    out->primitives.push_back(p);
  }
}

/// Cooks every primitive of glTF mesh `m` into `outputPath` as one mesh,
/// a section each, as write_primitive_outputs does, leaving it in
/// `outData` and naming each primitive as cooked there. `recorded` is what
/// its .cookmeta says was cooked. Returns kPrimitiveUnreadable, with the
/// primitives it read named as not imported, when none can be read or
/// they cannot share one mesh.
int cook_mesh_sections(const ModelCook &model, std::size_t m,
                       const char *outputPath, const ImportSettings &recorded,
                       PrimitiveData *outData) {
  MeshParts parts{};
  read_mesh_parts(model, m, &parts);
  if (parts.parts.empty()) {
    return kPrimitiveUnreadable;
  }
  if (!combine_primitives(parts.parts, parts.slots, outData)) {
    for (const std::size_t p : parts.primitives) {
      mark_not_imported(model.record, m, p,
                        "its mesh's primitives cannot be cooked as one mesh "
                        "(the cook log says why)");
    }
    return kPrimitiveUnreadable;
  }
  const int exitCode = write_primitive_outputs(
      *model.cook, outputPath, recorded, model.outputs, outData);
  if (exitCode != 0) {
    return exitCode;
  }
  for (const std::size_t p : parts.primitives) {
    mark_cooked(model.record, m, p, outputPath);
    model.cooked->push_back(CookedPrimitive{m, p, outputPath});
  }
  return 0;
}

/// Under importSettings.importAllPrimitives, cooks every glTF mesh but
/// the selected one as sections into "<base>.<mesh name>.mesh" beside the
/// selected one's output. A mesh with no name, or one whose sanitized
/// name another mesh already took, is named "mesh<index>" instead. A mesh
/// none of whose primitives can cook, or whose name still collides, is
/// named on stderr as not imported and the rest still cook; a failed
/// write fails the cook.
int cook_other_meshes(const ModelCook &model, std::size_t selectedMesh,
                      const std::string &base, const ImportSettings &cooked) {
  std::unordered_set<std::string> usedNames{};
  for (std::size_t m = 0U; m < model.data->meshes_count; ++m) {
    if (m == selectedMesh) {
      continue;
    }
    const char *label = mesh_label(*model.data, m);
    std::string name{};
    if (!derive_unique_clip_name((label[0] != '\0')
                                     ? std::string(label)
                                     : "mesh" + std::to_string(m),
                                 m, &usedNames, &name) &&
        !derive_unique_clip_name("mesh" + std::to_string(m), m, &usedNames,
                                 &name)) {
      std::fprintf(stderr,
                   "warning: not imported: mesh %zu '%s': its sub-asset name "
                   "\"%s\" is taken by another mesh\n",
                   m, label, name.c_str());
      for (std::size_t p = 0U; p < model.data->meshes[m].primitives_count;
           ++p) {
        mark_not_imported(model.record, m, p,
                          "its sub-asset name is taken by another mesh");
      }
      continue;
    }
    const std::string subPath = base + "." + name + ".mesh";
    ImportSettings recorded = cooked;
    recorded.meshIndex = static_cast<std::int32_t>(m);
    PrimitiveData meshData{};
    const int exitCode =
        cook_mesh_sections(model, m, subPath.c_str(), recorded, &meshData);
    if (exitCode == kPrimitiveUnreadable) {
      std::fprintf(stderr,
                   "warning: not imported: mesh %zu '%s': it cannot be cooked "
                   "(see the error above)\n",
                   m, label);
      continue;
    }
    if (exitCode != 0) {
      return exitCode;
    }
    std::printf("cooked mesh: %s (mesh %zu '%s', %u sections)\n",
                subPath.c_str(), m, label, section_count(meshData));
  }
  return 0;
}

/// Under importSettings.importAllPrimitives, cooks every primitive but the
/// selected one, `(*primitives)[0]`, into "<base>.<mesh name>_<primitive>.mesh"
/// beside the selected one's output, appending each to `primitives`; the
/// stamp gives each a sub-asset local id from that name, so a recook
/// keeps every id. A mesh with no name, or one whose sanitized name
/// another mesh already took, is named "mesh<index>" instead. A primitive
/// that cannot be read, or whose name still collides, is named on stderr
/// as not imported and the rest still cook; a failed write fails the
/// cook.
int cook_other_primitives(const PrimitiveCook &cook, const cgltf_data &data,
                          const ImportSettings &cooked,
                          std::vector<std::string> *outputs,
                          std::vector<CookedPrimitive> *primitives,
                          SourceContentsRecord *record) {
  const cgltf_size selectedMesh = (*primitives)[0].mesh;
  const cgltf_size selectedPrimitive = (*primitives)[0].primitive;
  const std::string base = cooked_output_base((*primitives)[0].path.c_str());
  std::unordered_set<std::string> usedNames{};
  std::size_t index = 0U;
  for (cgltf_size m = 0U; m < data.meshes_count; ++m) {
    const cgltf_mesh &mesh = data.meshes[m];
    const std::string meshName = ((mesh.name != nullptr) && (mesh.name[0] != '\0'))
                                     ? std::string(mesh.name)
                                     : "mesh" + std::to_string(m);
    for (cgltf_size p = 0U; p < mesh.primitives_count; ++p, ++index) {
      if ((m == selectedMesh) && (p == selectedPrimitive)) {
        continue;
      }
      const std::string suffix = "_" + std::to_string(p);
      std::string name{};
      if (!derive_unique_clip_name(meshName + suffix, index, &usedNames,
                                   &name) &&
          !derive_unique_clip_name("mesh" + std::to_string(m) + suffix, index,
                                   &usedNames, &name)) {
        std::fprintf(stderr,
                     "warning: not imported: mesh %zu '%s' primitive %zu: its "
                     "sub-asset name \"%s\" is taken by another primitive\n",
                     static_cast<std::size_t>(m), meshName.c_str(),
                     static_cast<std::size_t>(p), name.c_str());
        mark_not_imported(record, m, p,
                          "its sub-asset name is taken by another primitive");
        continue;
      }
      const std::string subPath = base + "." + name + ".mesh";
      ImportSettings recorded = cooked;
      recorded.meshIndex = static_cast<std::int32_t>(m);
      recorded.primitiveIndex = static_cast<std::int32_t>(p);
      PrimitiveData primitiveData{};
      const int exitCode = cook_primitive(cook, mesh.primitives[p],
                                          subPath.c_str(), recorded, outputs,
                                          &primitiveData);
      if (exitCode == kPrimitiveUnreadable) {
        std::fprintf(stderr,
                     "warning: not imported: mesh %zu '%s' primitive %zu: it "
                     "cannot be cooked (see the error above)\n",
                     static_cast<std::size_t>(m), meshName.c_str(),
                     static_cast<std::size_t>(p));
        mark_not_imported(record, m, p,
                          "it cannot be cooked (the cook log says why)");
        continue;
      }
      if (exitCode != 0) {
        return exitCode;
      }
      mark_cooked(record, m, p, subPath);
      std::printf("cooked primitive: %s (mesh %zu '%s' primitive %zu)\n",
                  subPath.c_str(), static_cast<std::size_t>(m),
                  meshName.c_str(), static_cast<std::size_t>(p));
      primitives->push_back(CookedPrimitive{m, p, subPath});
    }
  }
  return 0;
}

/// Writes the model prefab of the node hierarchy, naming every cooked
/// primitive, beside the primary, and records it when it is an output: the
/// model has none without an identity, or where an asset of its own has
/// the prefab's place.
int write_model_prefab(const ModelCook &model) {
  ModelPrefabCook prefab{};
  const char *primary = (*model.cooked)[0].path.c_str();
  prefab.inputPath = model.cook->inputPath;
  prefab.prefabPath = cooked_output_base(primary) + ".prefab";
  prefab.rootName =
      std::filesystem::path(model.cook->inputPath).stem().string();
  prefab.outputsStem = cooked_outputs_stem(
      CookSource{model.cook->inputPath, model.documents->source().guid},
      primary);
  prefab.settings = model.cook->settings;
  prefab.primitives = model.cooked;
  prefab.materials = model.materials;
  const int prefabExitCode =
      cook_model_prefab(*model.data, prefab, model.documents);
  if (std::find(model.outputs->begin(), model.outputs->end(),
                prefab.prefabPath) != model.outputs->end()) {
    model.record->modelPrefab =
        std::filesystem::path(prefab.prefabPath).filename().generic_string();
  }
  return prefabExitCode;
}

/// The selected primitive cooked into `outputPath`, leaving it in
/// `primary`; then, under importAllPrimitives, every other primitive and
/// the model prefab naming them all.
int cook_selected_primitive(const ModelCook &model,
                            const cgltf_primitive &selected,
                            const char *outputPath,
                            const ImportSettings &cooked,
                            PrimitiveData *primary) {
  const int exitCode = cook_primitive(*model.cook, selected, outputPath, cooked,
                                      model.outputs, primary);
  if (exitCode != 0) {
    return exitCode;
  }
  model.cooked->push_back(CookedPrimitive{
      static_cast<std::size_t>(cooked.meshIndex),
      static_cast<std::size_t>(cooked.primitiveIndex), outputPath});
  if (!cooked.importAllPrimitives) {
    return 0;
  }
  const int othersExitCode =
      cook_other_primitives(*model.cook, *model.data, cooked, model.outputs,
                            model.cooked, model.record);
  return (othersExitCode != 0) ? othersExitCode : write_model_prefab(model);
}

/// Under primitivesAsSections, the selected glTF mesh cooked as sections
/// into `outputPath`, leaving it in `primary`; under importAllPrimitives
/// every other mesh likewise; then each glTF material they use as a
/// material sub-asset, and under importAllPrimitives the model prefab
/// naming them all.
int cook_selected_mesh(const ModelCook &model, const char *outputPath,
                       const ImportSettings &cooked, PrimitiveData *primary) {
  const auto selected = static_cast<std::size_t>(cooked.meshIndex);
  const std::string base = cooked_output_base(outputPath);
  int exitCode =
      cook_mesh_sections(model, selected, outputPath, cooked, primary);
  if ((exitCode == 0) && cooked.importAllPrimitives) {
    exitCode = cook_other_meshes(model, selected, base, cooked);
  }
  if (exitCode == 0) {
    exitCode =
        cook_gltf_materials(*model.data, model.cook->inputPath, base,
                            *model.cooked, model.documents, model.materials);
  }
  return ((exitCode != 0) || !cooked.importAllPrimitives)
             ? exitCode
             : write_model_prefab(model);
}

/// Rewrites the primary output's .cookmeta with what the cook made of
/// every primitive, once the others are cooked. A source with one
/// primitive records nothing, so its .cookmeta is as it always was.
int record_source_contents(const PrimitiveCook &cook,
                           const PrimitiveData &primary,
                           const ImportSettings &cooked,
                           const CookedPrimitive &selected,
                           SourceContentsRecord *record) {
  if ((record->entries.size() + record->omitted) <= 1U) {
    return 0;
  }
  mark_cooked(record, selected.mesh, selected.primitive, selected.path);
  if (!write_metadata_file(cook.inputPath, selected.path.c_str(), primary,
                           cook.sourceHash, *cook.dependencies, cooked,
                           record)) {
    std::fprintf(stderr, "error: failed to write metadata sidecar\n");
    return 12;
  }
  return 0;
}

CookResult cook_gltf(const CookRequest &request) {
  const char *inputPath = request.inputPath;
  const char *outputPath = request.outputPath;
  const ImportSettings &importSettings = request.settings->mesh;
  const std::vector<DependencyDigest> &dependencyDigests =
      *request.dependencies;
  const std::uint64_t sourceHash = request.sourceHash;
  const std::uint64_t importSettingsHash = request.settingsKey;
  CookResult result{};
  std::vector<std::string> &cookedOutputs = result.outputs.paths;

  cgltf_options options{};
  cgltf_data *data = nullptr;
  const cgltf_result parseResult = cgltf_parse_file(&options, inputPath, &data);
  if ((parseResult != cgltf_result_success) || (data == nullptr)) {
    std::fprintf(stderr, "error: failed to parse glTF file: %s\n", inputPath);
    return failed(&result, 2);
  }

  const cgltf_result loadResult = cgltf_load_buffers(&options, data, inputPath);
  if (loadResult != cgltf_result_success) {
    report_unloaded_buffer(*data, loadResult, inputPath);
    cgltf_free(data);
    return failed(&result, 3);
  }

  // cgltf's accessor reads trust the document's counts and offsets; only
  // validation checks them against the loaded buffer sizes, so without it
  // an accessor that overruns its view cooks bytes from beyond the buffer.
  const cgltf_result validateResult = cgltf_validate(data);
  if (validateResult != cgltf_result_success) {
    std::fprintf(stderr, "error: glTF failed validation (%s): %s\n",
                 cgltf_result_name(validateResult), inputPath);
    cgltf_free(data);
    return failed(&result, 7);
  }

  if ((data->meshes_count == 0U) || (data->meshes[0].primitives_count == 0U) ||
      (data->meshes[0].primitives == nullptr)) {
    std::fprintf(stderr, "error: glTF has no mesh primitives\n");
    cgltf_free(data);
    return failed(&result, 4);
  }

  std::vector<std::uint32_t> jointRemap{};
  if (data->skins_count > 0U) {
    const int skeletalExitCode =
        cook_skeletal_assets(data, outputPath, &jointRemap, &cookedOutputs);
    if (skeletalExitCode != 0) {
      cgltf_free(data);
      return failed(&result, skeletalExitCode);
    }
  }

  const cgltf_size meshIdx =
      (importSettings.meshIndex >= 0 &&
       static_cast<cgltf_size>(importSettings.meshIndex) < data->meshes_count)
          ? static_cast<cgltf_size>(importSettings.meshIndex)
          : 0U;
  const cgltf_mesh &selectedMesh = data->meshes[meshIdx];
  // Only mesh 0 is validated at load; a meta-selected mesh needs its own
  // primitive check or primitives[0] below indexes an empty array.
  if (selectedMesh.primitives_count == 0U) {
    std::fprintf(stderr,
                 "error: selected mesh %zu has no primitives "
                 "(importSettings.meshIndex in %s.meta)\n",
                 static_cast<std::size_t>(meshIdx), inputPath);
    cgltf_free(data);
    return failed(&result, 5);
  }
  const cgltf_size primIdx =
      (importSettings.primitiveIndex >= 0 &&
       static_cast<cgltf_size>(importSettings.primitiveIndex) <
           selectedMesh.primitives_count)
          ? static_cast<cgltf_size>(importSettings.primitiveIndex)
          : 0U;

  report_uncooked(*data, importSettings, meshIdx, primIdx, inputPath);
  if ((importSettings.upAxis < 0) || (importSettings.upAxis > 2)) {
    std::fprintf(stderr, "warning: unknown upAxis %d ignored (treated Y-up)\n",
                 importSettings.upAxis);
  }

  // What was cooked, which the sidecar records: an index out of range
  // falls back to the first, and the sidecar must not claim the request.
  // A mesh of sections holds every primitive, so it records the first.
  ImportSettings cookedSettings = importSettings;
  cookedSettings.meshIndex = static_cast<std::int32_t>(meshIdx);
  cookedSettings.primitiveIndex = static_cast<std::int32_t>(
      importSettings.primitivesAsSections ? 0U : primIdx);

  const PrimitiveCook cook{inputPath, sourceHash, &dependencyDigests,
                           importSettingsHash,
                           jointRemap.empty() ? nullptr : &jointRemap,
                           &importSettings};
  PrimitiveData primitiveData{};
  std::vector<CookedPrimitive> primitives{};
  std::vector<CookedMaterial> materials{};
  SourceContentsRecord record = begin_source_contents(*data);
  DocumentWriter documents(*request.recorded, &result.outputs);
  const ModelCook model{&cook,       data,    &cookedOutputs, &documents,
                        &primitives, &record, &materials};
  int exitCode =
      importSettings.primitivesAsSections
          ? cook_selected_mesh(model, outputPath, cookedSettings,
                               &primitiveData)
          : cook_selected_primitive(model, selectedMesh.primitives[primIdx],
                                    outputPath, cookedSettings, &primitiveData);
  if (exitCode == 0) {
    exitCode = record_source_contents(cook, primitiveData, cookedSettings,
                                      primitives[0], &record);
  }
  cgltf_free(data);
  if (exitCode != 0) {
    return failed(&result, exitCode);
  }
  std::size_t subAssets = 0U;
  for (const CookedPrimitive &cooked : primitives) {
    subAssets += (cooked.path != outputPath) ? 1U : 0U;
  }

  char summary[320] = {};
  std::snprintf(summary, sizeof(summary),
                "packed mesh: vertices=%zu indices=%zu sections=%u uvs=%s "
                "skin=%s -> %s (+ .cookmeta)%s",
                primitiveData.interleavedVertices.size() /
                    primitive_stride_floats(primitiveData),
                primitiveData.indices.size(), section_count(primitiveData),
                primitiveData.hasUVs ? "yes" : "no",
                primitiveData.hasSkin ? "yes" : "no", outputPath,
                (subAssets > 0U) ? " and the rest of the source as sub-assets"
                                 : "");
  result.summary = summary;
  return result;
}

} // namespace

const Importer kGltfMeshImporter{"glTF mesh",
                                 content::AssetTypeTag::Mesh,
                                 kMeshCookLogicRevision,
                                 &hash_mesh_settings,
                                 &discover_gltf_dependencies,
                                 &cook_gltf,
                                 true};

} // namespace engine::tools

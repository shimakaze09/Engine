// Implements the mount walk behind register_mounted_assets: a recursive
// directory iteration over one mount's OS root that classifies each file
// by the asset type table and registers the runtime forms under their
// virtual paths. register_cook_outputs runs the same per-file step over
// the outputs one cook stamp lists. Cold path: filesystem iteration and its allocations are
// acceptable here and nowhere on a frame.

#include "engine/content/asset_catalog.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "engine/content/asset_metadata.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/core/string_util.h"

namespace engine::content {
namespace {

/// The authored identity of a file the walk is about to catalogue.
///
/// A file a cook stamp lists as its output has no sidecar -- it is
/// regenerable and belongs to the source that made it -- so its identity
/// is whatever the cook recorded for it, whatever its suffix: a model
/// prefab is a ".prefab" a glTF cooked. Any other source-policy asset
/// carries its own sidecar, so it is the primary asset of its own GUID.
/// The relationship is never inferred from the filename: "hero.mesh"
/// beside both "hero.gltf" and "hero.glb" has two equally plausible
/// producers, and picking one silently binds every reference to the
/// wrong asset.
///
/// A source's sidecar also carries its labels, written to `*outLabels`;
/// an output owns no sidecar and so no labels.
///
/// Returns a nil ref when nothing answers: the asset is still
/// catalogued and still reachable by path, and the caller reports it.
AssetRef resolve_authored_ref(const std::filesystem::path &osPath,
                              const std::string &relativePath,
                              const AssetClassification &classification,
                              const ProvenanceIndex &provenance,
                              AssetLabels *outLabels,
                              const char **outWhy) noexcept {
  const AssetRef fromCook =
      provenance_for_output(provenance, relativePath.c_str());
  if (asset_ref_is_valid(fromCook)) {
    return fromCook;
  }
  if (classification.source) {
    AssetSidecar sidecar{};
    switch (read_asset_sidecar(osPath.string().c_str(), &sidecar)) {
    case SidecarReadResult::Ok:
      *outLabels = sidecar.labels;
      return asset_ref_primary(sidecar.guid);
    case SidecarReadResult::Absent:
      *outWhy = "has no .meta sidecar, so it has no identity; import it "
                "(asset_packer --init-meta) rather than leaving references "
                "to it unresolvable";
      return AssetRef{};
    case SidecarReadResult::Unreadable:
      *outWhy = "has a .meta sidecar that cannot be read; repair it rather "
                "than letting the asset index without an identity";
      return AssetRef{};
    case SidecarReadResult::Malformed:
      *outWhy = "has a malformed .meta sidecar; repair it rather than "
                "letting the asset index without an identity";
      return AssetRef{};
    }
    return AssetRef{};
  }

  *outWhy = "is a cooked output no cook stamp claims, so which source "
            "produced it is unknown; recook it rather than guessing from "
            "its filename";
  return AssetRef{};
}

/// Gives a cooked output the dependency edges its cook stamp recorded:
/// the files the cook read beside the source, so a change to one reaches
/// the output through content::notify_asset_changed. An output whose
/// stamp names more than a record holds keeps the first ones and says
/// which asset lost the rest.
void add_cook_dependencies(const AssetCatalog &catalog,
                           const ProvenanceIndex &provenance,
                           const std::string &relativePath,
                           AssetMetadata *metadata) noexcept {
  const ProvenanceIndex::Entry *entry =
      find_provenance_entry(provenance, relativePath.c_str());
  if (entry == nullptr) {
    return;
  }
  std::size_t dropped = 0U;
  for (std::uint32_t i = 0U; i < entry->dependencyCount; ++i) {
    const AssetId dependency = asset_id_for_path(
        &catalog, provenance.dependencies[entry->firstDependency + i].c_str());
    if (dependency == kInvalidAssetId) {
      continue;
    }
    if (!asset_metadata_has_dependency(metadata, dependency) &&
        !asset_metadata_add_dependency(metadata, dependency)) {
      ++dropped;
    }
  }
  if (dropped > 0U) {
    char problem[160] = {};
    std::snprintf(problem, sizeof(problem),
                  "asset catalog: %zu of this asset's cook dependencies "
                  "exceed the %zu a record holds; changes to them will not "
                  "reach it",
                  dropped, AssetMetadata::kMaxDependencies);
    core::log_path_diagnostic(core::LogLevel::Warning, "assets",
                              metadata->filePath.data(), problem);
  }
}

/// One registered file, kept for the identity validation the walk runs
/// once it has seen the whole mount.
struct RegisteredEntry final {
  std::string virtualPath{};
  AssetRef ref{};
};

/// The indices of `entries` in the order `less` sorts them, ties kept in
/// walk order, so every set of equal entries is one run.
template <typename Less>
std::vector<std::size_t> sorted_indices(std::size_t count, Less less) {
  std::vector<std::size_t> order(count);
  for (std::size_t i = 0U; i < count; ++i) {
    order[i] = i;
  }
  std::stable_sort(order.begin(), order.end(), less);
  return order;
}

/// Orders refs by GUID then local id, for sorting and binary search.
bool ref_less(const AssetRef &a, const AssetRef &b) noexcept {
  const int guid = std::memcmp(&a.guid, &b.guid, sizeof(a.guid));
  return (guid != 0) ? (guid < 0) : (a.localId < b.localId);
}

/// Names every path in every set of entries that share an AssetRef, and
/// returns how many entries were involved. Never picks a winner: a
/// duplicate identity is an error to repair, and choosing between them
/// would silently rebind references somebody already wrote. Sorting keeps
/// it linear-logarithmic in the size of the mount.
std::size_t report_duplicate_refs(const std::vector<RegisteredEntry> &entries) {
  const auto refLess = [&entries](std::size_t lhs, std::size_t rhs) {
    return ref_less(entries[lhs].ref, entries[rhs].ref);
  };
  const std::vector<std::size_t> order =
      sorted_indices(entries.size(), refLess);
  std::size_t offenders = 0U;
  for (std::size_t start = 0U; start < order.size();) {
    std::size_t end = start + 1U;
    while ((end < order.size()) &&
           (entries[order[end]].ref == entries[order[start]].ref)) {
      ++end;
    }
    const AssetRef &ref = entries[order[start]].ref;
    if (((end - start) > 1U) && asset_ref_is_valid(ref)) {
      char guidText[kAssetGuidTextLength + 1U] = {};
      static_cast<void>(
          format_asset_guid(ref.guid, guidText, sizeof(guidText)));
      char message[256] = {};
      std::snprintf(message, sizeof(message),
                    "asset catalog: %s (local id %016llx) is claimed by more "
                    "than one asset; repair the duplicate rather than "
                    "letting references resolve to whichever indexed last",
                    guidText, static_cast<unsigned long long>(ref.localId));
      core::log_message(core::LogLevel::Error, "assets", message);
      for (std::size_t i = start; i < end; ++i) {
        core::log_path_diagnostic(core::LogLevel::Error, "assets",
                                  entries[order[i]].virtualPath.c_str(),
                                  "asset catalog: claims that identity");
        ++offenders;
      }
    }
    start = end;
  }
  return offenders;
}

/// Every identity the catalog held before this mount was walked, with the
/// path that holds it, sorted by ref: another mount's assets (the engine's,
/// the project's, an earlier package's) that a new asset must not claim.
std::vector<RegisteredEntry> snapshot_prior_refs(const AssetCatalog *catalog) {
  std::vector<RegisteredEntry> prior{};
  const std::size_t count = asset_catalog_record_count(catalog);
  prior.reserve(count);
  for (std::size_t i = 0U; i < count; ++i) {
    const AssetMetadata *record = asset_catalog_record(catalog, i);
    if ((record != nullptr) && asset_ref_is_valid(record->ref)) {
      prior.push_back(
          RegisteredEntry{std::string(record->filePath.data()), record->ref});
    }
  }
  std::sort(prior.begin(), prior.end(),
            [](const RegisteredEntry &a, const RegisteredEntry &b) {
              return ref_less(a.ref, b.ref);
            });
  return prior;
}

/// Names every asset this registration added whose identity an asset the
/// catalog held before it already holds, and returns how many there were.
/// For a mount walk that asset is in an earlier mount, and two mounts are
/// separate directories, so a GUID in both is a copied sidecar; for one
/// cook it is anywhere. Either way a reference to it would resolve to
/// whichever was catalogued first.
std::size_t
report_refs_held_elsewhere(const std::vector<RegisteredEntry> &prior,
                           const std::vector<RegisteredEntry> &registered) {
  std::size_t offenders = 0U;
  for (const RegisteredEntry &entry : registered) {
    if (!asset_ref_is_valid(entry.ref)) {
      continue;
    }
    const auto found =
        std::lower_bound(prior.begin(), prior.end(), entry.ref,
                         [](const RegisteredEntry &held, const AssetRef &ref) {
                           return ref_less(held.ref, ref);
                         });
    if ((found == prior.end()) || !(found->ref == entry.ref)) {
      continue;
    }
    char message[512] = {};
    std::snprintf(message, sizeof(message),
                  "asset catalog: claims the identity %s already holds; "
                  "give one of them a new identity rather than letting "
                  "references resolve to whichever indexed first",
                  found->virtualPath.c_str());
    core::log_path_diagnostic(core::LogLevel::Error, "assets",
                              entry.virtualPath.c_str(), message);
    ++offenders;
  }
  return offenders;
}

/// Names every path that differs from another only by letter case, and
/// returns how many were involved.
std::size_t
report_case_collisions(const std::vector<RegisteredEntry> &entries) {
  std::vector<std::string> folded(entries.size());
  for (std::size_t i = 0U; i < entries.size(); ++i) {
    folded[i] = entries[i].virtualPath;
    for (char &ch : folded[i]) {
      ch = core::ascii_lower(ch);
    }
  }
  const std::vector<std::size_t> order = sorted_indices(
      entries.size(), [&folded](std::size_t lhs, std::size_t rhs) {
        return folded[lhs] < folded[rhs];
      });
  std::size_t offenders = 0U;
  for (std::size_t start = 0U; start < order.size();) {
    std::size_t end = start + 1U;
    while ((end < order.size()) &&
           (folded[order[end]] == folded[order[start]])) {
      ++end;
    }
    if ((end - start) > 1U) {
      for (std::size_t i = start; i < end; ++i) {
        core::log_path_diagnostic(
            core::LogLevel::Error, "assets",
            entries[order[i]].virtualPath.c_str(),
            "asset catalog: differs from another asset only by letter case, "
            "so this project is one file on Windows and macOS and two on "
            "Linux; rename one of them");
        ++offenders;
      }
    }
    start = end;
  }
  return offenders;
}

/// Logs what registering `what` (a mount, or one cook's stamp) did, and
/// an Error summing up why it did not index cleanly when it did not.
void log_mount_summary(const MountRegistration &result,
                       const char *what) noexcept {
  char message[384] = {};
  std::snprintf(message, sizeof(message),
                "asset catalog: %zu registered, %zu already known, %zu "
                "skipped, %zu refused from '%s'",
                result.registered, result.alreadyKnown, result.skipped,
                result.refused, what);
  core::log_message(core::LogLevel::Trace, "assets", message);
  if (!result.ok) {
    char failure[512] = {};
    std::snprintf(failure, sizeof(failure),
                  "asset catalog: '%s' did not index cleanly: %zu refused, "
                  "%zu without an identity, %zu claiming a duplicate, %zu "
                  "colliding only by case. Every offending path is named "
                  "above.",
                  what, result.refused, result.unidentified,
                  result.duplicateRefs, result.caseCollisions);
    core::log_message(core::LogLevel::Error, "assets", failure);
  }
}

/// Where a registration puts what it finds: the catalog, the mount its
/// paths are named under, and which cook produced which output.
struct CatalogueTarget final {
  AssetCatalog *catalog = nullptr;
  const char *mountPrefix = nullptr;
  const ProvenanceIndex *provenance = nullptr;
};

/// What a registration has done so far, and every file it added, kept
/// for the identity validation it runs once it has seen them all.
struct RegistrationTally final {
  MountRegistration result{};
  std::vector<RegisteredEntry> registered{};
};

/// A file's record as the catalog will hold it, its author's labels, and
/// why it has no identity when it has none.
struct DescribedFile final {
  AssetMetadata metadata{};
  AssetLabels labels{};
  const char *unidentifiedWhy = nullptr;
};

/// Builds the record of the file at `osPath`, `generic` below the mount's
/// root, classified as `classification`. False when it cannot be recorded
/// whole: its virtual path does not fit, or names no id.
bool describe_file(const CatalogueTarget &target,
                   const std::filesystem::path &osPath,
                   const std::string &generic,
                   const AssetClassification &classification,
                   DescribedFile *out) noexcept {
  AssetMetadata &metadata = out->metadata;
  const int written =
      std::snprintf(metadata.filePath.data(), metadata.filePath.size(),
                    "%s/%s", target.mountPrefix, generic.c_str());
  if ((written < 0) ||
      (static_cast<std::size_t>(written) >= metadata.filePath.size())) {
    // An identity that does not fit whole would name a different asset.
    core::log_path_diagnostic(core::LogLevel::Warning, "assets",
                              generic.c_str(),
                              "asset catalog: the path is too long to "
                              "record under the mount; the asset is not "
                              "catalogued");
    return false;
  }
  metadata.assetId = asset_id_for_path(target.catalog, metadata.filePath.data());
  metadata.typeTag = classification.tag;
  metadata.ref =
      resolve_authored_ref(osPath, generic, classification, *target.provenance,
                           &out->labels, &out->unidentifiedWhy);
  // The author's labels become the record's tags. Only added, never
  // cleared: a record a loader registered first keeps tags of its own.
  for (std::size_t i = 0U; i < out->labels.count; ++i) {
    static_cast<void>(
        asset_metadata_add_tag(&metadata, out->labels.names[i].data()));
  }
  if (metadata.assetId == kInvalidAssetId) {
    return false;
  }
  // Whatever a cook stamp claims carries the edges it recorded; an
  // authored file has none, so the lookup finds nothing for it.
  add_cook_dependencies(*target.catalog, *target.provenance, generic, &metadata);
  return true;
}

/// Adds the described file to the catalog unless its id has a record,
/// and counts the outcome in `tally`.
void insert_file(const CatalogueTarget &target, const DescribedFile &file,
                 RegistrationTally *tally) {
  MountRegistration &result = tally->result;
  const AssetMetadata &metadata = file.metadata;
  const CatalogInsert insert =
      register_asset_metadata_if_absent(target.catalog, metadata);
  if (insert == CatalogInsert::AlreadyKnown) {
    for (std::size_t i = 0U; i < file.labels.count; ++i) {
      static_cast<void>(add_asset_tag(target.catalog, metadata.assetId,
                                      file.labels.names[i].data()));
    }
    ++result.alreadyKnown;
    return;
  }
  if (insert == CatalogInsert::Refused) {
    char problem[192] = {};
    std::snprintf(problem, sizeof(problem),
                  "asset catalog: the catalog holds its limit of %zu "
                  "records, or has no memory for more; this asset is not "
                  "catalogued",
                  target.catalog->recordLimit);
    core::log_path_diagnostic(core::LogLevel::Warning, "assets",
                              metadata.filePath.data(), problem);
    ++result.refused;
    return;
  }
  ++result.registered;
  tally->registered.push_back(
      RegisteredEntry{std::string(metadata.filePath.data()), metadata.ref});
  if (file.unidentifiedWhy != nullptr) {
    char problem[320] = {};
    std::snprintf(problem, sizeof(problem), "asset catalog: this asset %s",
                  file.unidentifiedWhy);
    core::log_path_diagnostic(core::LogLevel::Error, "assets",
                              metadata.filePath.data(), problem);
    ++result.unidentified;
  }
}

/// Catalogues the file at `osPath`, `generic` below the mount's root with
/// '/' separators: a hidden path or a form the runtime does not load is
/// skipped, anything else is described and inserted.
void catalogue_file(const CatalogueTarget &target,
                    const std::filesystem::path &osPath,
                    const std::string &generic, RegistrationTally *tally) {
  if (generic.empty() || is_hidden_content_path(generic.c_str())) {
    ++tally->result.skipped;
    return;
  }
  const AssetClassification classification =
      classify_asset_path(generic.c_str());
  if (!asset_is_runtime_form(classification)) {
    ++tally->result.skipped;
    return;
  }
  DescribedFile file{};
  if (!describe_file(target, osPath, generic, classification, &file)) {
    ++tally->result.refused;
    return;
  }
  insert_file(target, file, tally);
}

/// Validates the identities `tally` added, against each other and against
/// `prior`, what the catalog held before; logs the outcome as `what`'s;
/// and returns it.
MountRegistration finish_registration(RegistrationTally *tally,
                                      const std::vector<RegisteredEntry> &prior,
                                      const char *what) {
  MountRegistration &result = tally->result;
  result.duplicateRefs = report_duplicate_refs(tally->registered) +
                         report_refs_held_elsewhere(prior, tally->registered);
  result.caseCollisions = report_case_collisions(tally->registered);
  result.ok = (result.refused == 0U) && (result.unidentified == 0U) &&
              (result.duplicateRefs == 0U) && (result.caseCollisions == 0U);
  log_mount_summary(result, what);
  return result;
}

/// Whether a component of `relative` is hidden, its last one only counting
/// with `andName`.
bool has_hidden_component(const char *relative, bool andName) noexcept {
  if (relative == nullptr) {
    return false;
  }
  // Each component runs from `start` to the next separator or the end.
  const char *start = relative;
  for (const char *at = relative;; ++at) {
    const bool end = *at == '\0';
    if (end || (*at == '/') || (*at == '\\')) {
      if ((at > start) && (!end || andName) &&
          ((*start == '.') || (*(at - 1) == '~'))) {
        return true;
      }
      if (end) {
        return false;
      }
      start = at + 1;
    }
  }
}

} // namespace

bool is_hidden_content_path(const char *relative) noexcept {
  return has_hidden_component(relative, true);
}

bool is_in_hidden_content_folder(const char *relative) noexcept {
  return has_hidden_component(relative, false);
}

MountRegistration register_mounted_assets(AssetCatalog *catalog,
                                          const char *mountPrefix,
                                          const char *osRoot) noexcept {
  if ((catalog == nullptr) || (mountPrefix == nullptr) ||
      (mountPrefix[0] == '\0') || (osRoot == nullptr) || (osRoot[0] == '\0')) {
    return MountRegistration{};
  }

  std::error_code ec{};
  const std::filesystem::path root(osRoot);
  std::filesystem::recursive_directory_iterator it(
      root, std::filesystem::directory_options::skip_permission_denied, ec);
  if (ec) {
    core::log_path_diagnostic(core::LogLevel::Warning, "assets", mountPrefix,
                              "asset catalog: the mount's directory cannot "
                              "be walked; saved references will not resolve "
                              "until their assets load by path");
    return MountRegistration{};
  }

  // Read once for the whole walk: the stamps say which source produced
  // each cooked output, and re-reading them per file would be O(n^2).
  // The index is freed with the walk rather than held for the process's
  // life.
  const auto provenance = std::make_unique<ProvenanceIndex>();
  static_cast<void>(
      build_provenance_index(osRoot, mountPrefix, provenance.get()));

  // Identity is validated across the whole mount once the walk has seen
  // every asset, rather than per file, and against the mounts catalogued
  // before it.
  const std::vector<RegisteredEntry> prior = snapshot_prior_refs(catalog);
  const CatalogueTarget target{catalog, mountPrefix, provenance.get()};
  RegistrationTally tally{};
  const std::filesystem::recursive_directory_iterator end{};
  for (; it != end; it.increment(ec)) {
    if (ec) {
      break;
    }
    const std::filesystem::directory_entry &entry = *it;
    std::error_code kindEc{};
    if (entry.is_symlink(kindEc) || kindEc) {
      continue;
    }
    if (!entry.is_regular_file(kindEc) || kindEc) {
      continue;
    }
    const std::filesystem::path relative =
        std::filesystem::relative(entry.path(), root, kindEc);
    if (kindEc) {
      ++tally.result.skipped;
      continue;
    }
    catalogue_file(target, entry.path(), relative.generic_string(), &tally);
  }
  return finish_registration(&tally, prior, mountPrefix);
}

MountRegistration register_cook_outputs(AssetCatalog *catalog,
                                        const char *mountPrefix,
                                        const char *osRoot,
                                        const char *stampOsPath) noexcept {
  if ((catalog == nullptr) || (mountPrefix == nullptr) ||
      (mountPrefix[0] == '\0') || (osRoot == nullptr) || (osRoot[0] == '\0') ||
      (stampOsPath == nullptr) || (stampOsPath[0] == '\0')) {
    return MountRegistration{};
  }
  const auto provenance = std::make_unique<ProvenanceIndex>();
  if (!index_cook_stamp(stampOsPath, osRoot, mountPrefix, provenance.get())) {
    core::log_path_diagnostic(core::LogLevel::Warning, "assets", stampOsPath,
                              "asset catalog: the cook stamp cannot be read, "
                              "so what the cook made is catalogued only when "
                              "the project is next opened");
    return MountRegistration{};
  }

  const std::vector<RegisteredEntry> prior = snapshot_prior_refs(catalog);
  const CatalogueTarget target{catalog, mountPrefix, provenance.get()};
  RegistrationTally tally{};
  // An output whose path is too long to index cannot be recorded whole.
  tally.result.refused = provenance->overflowed;
  const std::filesystem::path root(osRoot);
  for (const ProvenanceIndex::Entry &entry : provenance->entries) {
    const std::filesystem::path osPath = root / entry.relativePath;
    std::error_code ec{};
    if (!std::filesystem::is_regular_file(osPath, ec) || ec) {
      // The stamp is written last, so an output it names that is not there
      // was removed since; there is nothing to catalogue.
      ++tally.result.skipped;
      continue;
    }
    catalogue_file(target, osPath, entry.relativePath, &tally);
  }
  return finish_registration(&tally, prior, stampOsPath);
}

const char *builtin_mesh_path(BuiltinMesh mesh) noexcept {
  switch (mesh) {
  case BuiltinMesh::Plane:
    return "builtin://plane";
  case BuiltinMesh::Cube:
    return "builtin://cube";
  case BuiltinMesh::Sphere:
    return "builtin://sphere";
  case BuiltinMesh::Cylinder:
    return "builtin://cylinder";
  case BuiltinMesh::Capsule:
    return "builtin://capsule";
  case BuiltinMesh::Pyramid:
    return "builtin://pyramid";
  case BuiltinMesh::GrassTuft:
    return "builtin://grass";
  case BuiltinMesh::Count:
  default:
    return nullptr;
  }
}

bool register_builtin_mesh_record(AssetCatalog *catalog,
                                  BuiltinMesh mesh) noexcept {
  const char *path = builtin_mesh_path(mesh);
  if ((catalog == nullptr) || (path == nullptr)) {
    return false;
  }
  AssetMetadata metadata{};
  metadata.assetId = asset_id_for_path(catalog, path);
  metadata.typeTag = AssetTypeTag::Mesh;
  metadata.ref = asset_ref_primary(builtin_asset_guid(path));
  write_metadata_path(&metadata.filePath, path);
  return register_asset_metadata_if_absent(catalog, metadata) !=
         CatalogInsert::Refused;
}

} // namespace engine::content

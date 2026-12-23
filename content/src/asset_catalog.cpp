// Implements the mount walk behind register_mounted_assets in three steps:
// it finds the files below one mount's OS root that the runtime loads, by the
// asset type table, each with the identity it carries; it moves every record
// whose identity is now at another path there, and out of the way those whose
// path is no longer theirs; and then it registers each file under its virtual
// path, or matches it with the record it has.
// register_cook_outputs takes the last two over the outputs one cook stamp
// lists. Cold path: walking a folder and allocating are acceptable here and
// nowhere on a frame.

#include "engine/content/asset_catalog.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "engine/content/asset_metadata.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/content_walk.h"
#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/core/string_util.h"

namespace engine::content {
namespace {

/// A file a registration met that the runtime loads.
struct FoundFile final {
  /// Its path below the mount's root, '/'-separated, and under the mount.
  std::string relative{};
  std::string virtualPath{};
  AssetTypeTag typeTag = AssetTypeTag::Unknown;
  /// The identity it carries; nil without one, and `unidentifiedWhy` says
  /// why, to read after "this asset", if there is something to say.
  AssetRef ref{};
  const char *unidentifiedWhy = nullptr;
  /// Whether it is about to get one (MountRegistration::awaitingIdentity).
  bool awaitsIdentity = false;
  /// Its author's labels; null without any.
  std::unique_ptr<AssetLabels> labels{};
  /// Whether its record came to it from another path.
  bool followed = false;
};

/// Where a registration puts what it finds: the catalog, the mount its
/// paths are named under, that mount's folder on disk, which cook produced
/// which output, and what is known of its files.
struct CatalogueTarget final {
  AssetCatalog *catalog = nullptr;
  const char *mountPrefix = nullptr;
  const char *osRoot = nullptr;
  const ProvenanceIndex *provenance = nullptr;
  /// MountWalk::identified.
  bool identified = false;
};

/// Says of `file`, a source with no sidecar that no cook stamp lists, whether
/// it is about to get an identity, and why it has none if there is something
/// to say.
void explain_no_sidecar(const CatalogueTarget &target, FoundFile *file) {
  switch (document_maker(*target.provenance, target.osRoot,
                         file->relative.c_str())) {
  case DocumentMaker::UnfinishedCook:
    file->awaitsIdentity = true;
    file->unidentifiedWhy =
        "is named after a model whose cook has not finished, which gives it "
        "its identity, or shows that it is its author's";
    return;
  case DocumentMaker::FormerCook:
    file->unidentifiedWhy =
        "is as the cook of a model made it, but no cook stamp lists it any "
        "more, so it has no identity; cook the model again, or delete it";
    return;
  case DocumentMaker::Author:
    break;
  }
  file->awaitsIdentity = target.identified;
  if (!target.identified) {
    file->unidentifiedWhy =
        "has no .meta sidecar, so it has no identity; import it "
        "(asset_packer --init-meta) rather than leaving references to it "
        "unresolvable";
  }
}

/// Reads the identity `file`, at `osPath`, carries into it.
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
/// A source's sidecar also carries its labels; an output owns no sidecar
/// and so no labels. A file with no identity is still catalogued and still
/// reachable by path, and the caller reports it.
void read_identity(const CatalogueTarget &target,
                   const std::filesystem::path &osPath, bool source,
                   FoundFile *file) {
  file->ref = provenance_for_output(*target.provenance, file->relative.c_str());
  if (asset_ref_is_valid(file->ref)) {
    return;
  }
  if (!source) {
    file->awaitsIdentity = output_awaits_cook(*target.provenance, target.osRoot,
                                              file->relative.c_str());
    file->unidentifiedWhy =
        file->awaitsIdentity
            ? "is a cooked output named after a model whose cook has not "
              "finished, which gives it its identity"
            : "is a cooked output no cook stamp claims, so which source "
              "produced it is unknown; recook it rather than guessing from "
              "its filename";
    return;
  }
  const std::string path = osPath.string();
  AssetSidecar sidecar{};
  switch (read_asset_sidecar(path.c_str(), &sidecar)) {
  case SidecarReadResult::Ok:
    file->ref = asset_ref_primary(sidecar.guid);
    if (sidecar.labels.count > 0U) {
      file->labels = std::make_unique<AssetLabels>(sidecar.labels);
    }
    return;
  case SidecarReadResult::Absent:
    explain_no_sidecar(target, file);
    return;
  case SidecarReadResult::Unreadable:
    file->unidentifiedWhy =
        "has a .meta sidecar that cannot be read; repair it rather than "
        "letting the asset index without an identity";
    return;
  case SidecarReadResult::Malformed:
    file->unidentifiedWhy =
        "has a malformed .meta sidecar; repair it rather than letting the "
        "asset index without an identity";
    return;
  }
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

/// A record: its id, its path and the identity it is catalogued under.
struct RegisteredEntry final {
  AssetId id = kInvalidAssetId;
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

/// Names every path in every set of entries that share an AssetRef, and
/// returns how many entries were involved. Never picks a winner: a
/// duplicate identity is an error to repair, and choosing between them
/// would silently rebind references somebody already wrote. Sorting keeps
/// it linear-logarithmic in the size of the mount.
std::size_t report_duplicate_refs(const std::vector<RegisteredEntry> &entries) {
  const auto refLess = [&entries](std::size_t lhs, std::size_t rhs) {
    return asset_ref_precedes(entries[lhs].ref, entries[rhs].ref);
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
      char message[320] = {};
      std::snprintf(message, sizeof(message),
                    "asset catalog: %s (local id %016llx) is claimed by more "
                    "than one asset, so nothing says which a reference to it "
                    "means; delete the .meta of each copy, or for a cooked "
                    "file that of its source, for a new identity",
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

/// Every identity the catalog holds, with the record that holds it, sorted by
/// ref and, for one that several hold, by when each was registered: before a
/// mount is walked, those of other mounts' assets and, when it was walked
/// before, its own.
std::vector<RegisteredEntry> snapshot_prior_refs(const AssetCatalog *catalog) {
  std::vector<RegisteredEntry> prior{};
  const std::size_t count = asset_catalog_record_count(catalog);
  prior.reserve(count);
  for (std::size_t i = 0U; i < count; ++i) {
    const AssetMetadata *record = asset_catalog_record(catalog, i);
    if ((record != nullptr) && asset_ref_is_valid(record->ref)) {
      prior.push_back(RegisteredEntry{record->assetId, record->filePath.data(),
                                      record->ref});
    }
  }
  std::stable_sort(prior.begin(), prior.end(),
                   [](const RegisteredEntry &a, const RegisteredEntry &b) {
                     return asset_ref_precedes(a.ref, b.ref);
                   });
  return prior;
}

/// The first entry of `held`, a snapshot_prior_refs, for `ref`, which is the
/// record a reference resolves to; nullptr when it has none, as for a nil
/// ref.
template <typename Entries>
auto find_held(Entries &held, const AssetRef &ref) noexcept
    -> decltype(held.data()) {
  const auto found = std::lower_bound(
      held.begin(), held.end(), ref,
      [](const RegisteredEntry &entry, const AssetRef &wanted) {
        return asset_ref_precedes(entry.ref, wanted);
      });
  return (asset_ref_is_valid(ref) && (found != held.end()) &&
          (found->ref == ref))
             ? &*found
             : nullptr;
}

/// Names every asset this registration added or identified whose identity
/// another asset held before it, and returns how many there were. The two
/// are separate files, so one has a copied sidecar, and a reference would
/// resolve to whichever was catalogued first.
std::size_t
report_refs_held_elsewhere(const std::vector<RegisteredEntry> &prior,
                           const std::vector<RegisteredEntry> &claims) {
  std::size_t offenders = 0U;
  for (const RegisteredEntry &entry : claims) {
    const RegisteredEntry *found = find_held(prior, entry.ref);
    if ((found == nullptr) || (found->virtualPath == entry.virtualPath)) {
      continue;
    }
    char message[512] = {};
    std::snprintf(message, sizeof(message),
                  "asset catalog: claims the identity %s already holds, so "
                  "references go to that one; delete the .meta of the one "
                  "that is a copy, or for a cooked file that of its source, "
                  "for a new identity",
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
                "asset catalog: %zu registered, %zu already known (%zu with "
                "a new identity), %zu moved, %zu waiting for an identity, "
                "%zu skipped, %zu refused from '%s'",
                result.registered, result.alreadyKnown, result.reidentified,
                result.relocated, result.awaitingIdentity, result.skipped,
                result.refused, what);
  core::log_message(core::LogLevel::Trace, "assets", message);
  if ((result.refused + result.unidentified + result.duplicateRefs +
       result.caseCollisions) > 0U) {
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

/// What a registration has met and done so far.
struct Registration final {
  MountRegistration result{};
  /// What the runtime loads, in the order it was met.
  std::vector<FoundFile> found{};
  /// What held each identity before (snapshot_prior_refs); an entry's path
  /// follows its record.
  std::vector<RegisteredEntry> prior{};
  /// Every file added, or given an identity its record did not have, for
  /// the validation that runs once every file has been seen.
  std::vector<RegisteredEntry> claims{};
  std::vector<RelocatedAsset> relocated{};
  /// The mount's cooked_sources, once they were asked for.
  std::optional<std::vector<AssetGuid>> sources{};
};

/// Adds the file at `osPath`, `generic` below the mount's root with '/'
/// separators, to what `work` found: a hidden path or a form the runtime
/// does not load is skipped.
void find_file(const CatalogueTarget &target,
               const std::filesystem::path &osPath, const std::string &generic,
               Registration *work) {
  const AssetClassification classification =
      classify_asset_path(generic.c_str());
  if (generic.empty() || is_hidden_content_path(generic.c_str()) ||
      !asset_is_runtime_form(classification)) {
    ++work->result.skipped;
    return;
  }
  FoundFile file{};
  file.relative = generic;
  file.virtualPath = std::string(target.mountPrefix) + "/" + generic;
  file.typeTag = classification.tag;
  if (file.virtualPath.size() >= sizeof(AssetMetadata::filePath)) {
    // An identity that does not fit whole would name a different asset.
    core::log_path_diagnostic(core::LogLevel::Warning, "assets",
                              generic.c_str(),
                              "asset catalog: the path is too long to "
                              "record under the mount; the asset is not "
                              "catalogued");
    ++work->result.refused;
    return;
  }
  read_identity(target, osPath, classification.source, &file);
  work->found.push_back(std::move(file));
}

/// Whether the file the record `held` was made for has left its path, given
/// that `found` has its identity at another. A path of another mount is taken
/// to be there: this registration has not looked. So is a file with no
/// identity now, which may be the one whose sidecar went elsewhere.
bool file_left(const CatalogueTarget &target, const RegisteredEntry &held,
               const std::vector<FoundFile> &found) {
  const std::string prefix = std::string(target.mountPrefix) + "/";
  if (!held.virtualPath.starts_with(prefix)) {
    return false;
  }
  std::error_code ec{};
  const std::filesystem::path root(target.osRoot);
  if (!std::filesystem::exists(root / held.virtualPath.substr(prefix.size()),
                               ec)) {
    return !ec;
  }
  // Another asset's file may be there now, or, where the file system folds
  // case, this one under other letters.
  const FoundFile *there = nullptr;
  for (const FoundFile &file : found) {
    if (file.virtualPath == held.virtualPath) {
      there = &file;
      break;
    }
    if ((there == nullptr) &&
        core::equals_ignoring_case(file.virtualPath.c_str(),
                                   held.virtualPath.c_str())) {
      there = &file;
    }
  }
  return (there != nullptr) && asset_ref_is_valid(there->ref);
}

/// A record and the file, at another path, that has its identity now.
struct Follower final {
  AssetId id = kInvalidAssetId;
  FoundFile *file = nullptr;
};

/// Every record whose file is at another path now. An identity's record is
/// the first registered, which is the one its references resolve to, and an
/// identity met at several new paths goes to the first in byte order.
std::vector<Follower> find_followers(const CatalogueTarget &target,
                                     Registration *work) {
  std::vector<FoundFile *> files{};
  for (FoundFile &file : work->found) {
    if (find_held(work->prior, file.ref) != nullptr) {
      files.push_back(&file);
    }
  }
  std::sort(files.begin(), files.end(),
            [](const FoundFile *a, const FoundFile *b) {
              return (a->ref == b->ref) ? (a->virtualPath < b->virtualPath)
                                        : asset_ref_precedes(a->ref, b->ref);
            });
  std::vector<Follower> followers{};
  for (std::size_t start = 0U; start < files.size();) {
    const RegisteredEntry &held = *find_held(work->prior, files[start]->ref);
    bool stayed = false;
    std::size_t end = start;
    for (; (end < files.size()) && (files[end]->ref == held.ref); ++end) {
      stayed = stayed || (files[end]->virtualPath == held.virtualPath);
    }
    if (!stayed && file_left(target, held, work->found)) {
      followers.push_back(Follower{held.id, files[start]});
    }
    start = end;
  }
  return followers;
}

/// Moves the record `id` from `path`, which a file with another record's
/// identity has now, to a name no walk ever finds content at: the path with a
/// "~" after it, as many as it takes. What still names the record finds no
/// file there, as after any other delete. False when that does not fit.
bool put_aside(AssetCatalog *catalog, AssetId id, std::string path) {
  do {
    path += '~';
  } while (find_asset_metadata_by_path(catalog, path.c_str()) != nullptr);
  return relocate_asset(catalog, id, path.c_str()) ==
         AssetRelocation::Relocated;
}

/// The identities of the mount's sources of which the catalog holds what they
/// were cooked to and not themselves, the models, in the order
/// core::asset_guid_precedes gives. One that is hidden or whose sidecar does
/// not read is left out.
std::vector<AssetGuid> cooked_sources(const char *osRoot) {
  std::vector<AssetGuid> sources{};
  static_cast<void>(walk_content(osRoot, [&sources](const WalkedPath &path) {
    if (is_hidden_content_path(path.relative.c_str())) {
      return false;
    }
    const AssetClassification type = classify_asset_path(path.relative.c_str());
    AssetSidecar sidecar{};
    if (!path.folder && type.source &&
        (asset_type_descriptor(type.tag).policy == AssetSourcePolicy::Cooked) &&
        (read_asset_sidecar(path.entry.path().string().c_str(), &sidecar) ==
         SidecarReadResult::Ok)) {
      sources.push_back(sidecar.guid);
    }
    return true;
  }));
  std::sort(sources.begin(), sources.end(), core::asset_guid_precedes);
  return sources;
}

/// The record at `file`'s path when it is not `file`'s to take, else null: that
/// of what another model was cooked to. While that model is in the mount the
/// asset is not gone, whatever took its file's place: the model's next cook
/// makes it again, under the name it has then. One that no reference to the
/// asset resolves to is a copy's, and stays with its file when that gets the
/// identity of its own.
const AssetMetadata *find_displaced(const CatalogueTarget &target,
                                    const FoundFile &file, Registration *work) {
  const AssetMetadata *there =
      find_asset_metadata_by_path(target.catalog, file.virtualPath.c_str());
  if ((there == nullptr) || file.followed || !asset_ref_is_valid(file.ref) ||
      !asset_ref_is_valid(there->ref) || (there->ref.guid == file.ref.guid)) {
    return nullptr;
  }
  const RegisteredEntry *holder = find_held(work->prior, there->ref);
  if ((holder != nullptr) && (holder->id != there->assetId)) {
    return nullptr;
  }
  if (!work->sources.has_value()) {
    work->sources = cooked_sources(target.osRoot);
  }
  return std::binary_search(work->sources->begin(), work->sources->end(),
                            there->ref.guid, core::asset_guid_precedes)
             ? there
             : nullptr;
}

/// Where a record this registration moves was, and whether it followed its
/// file.
struct Before final {
  std::string path{};
  bool followed = false;
};

/// Moves the record of every file `work` found at another path there, before
/// any file is catalogued by its path: files that took one another's place
/// each keep their own record and id.
void follow_moved_files(const CatalogueTarget &target, Registration *work) {
  const std::vector<Follower> followers = find_followers(target, work);
  std::map<AssetId, Before> moved{};
  // First every record at a path another one goes to makes way, since each may
  // itself be on its way to a third.
  for (const Follower &follower : followers) {
    const std::string &path = follower.file->virtualPath;
    const AssetMetadata *there =
        find_asset_metadata_by_path(target.catalog, path.c_str());
    if ((there != nullptr) && (there->assetId != follower.id)) {
      const AssetId id = there->assetId;
      if (put_aside(target.catalog, id, path)) {
        moved.try_emplace(id, Before{path, false});
      }
    }
  }
  for (const Follower &follower : followers) {
    const std::string from =
        find_asset_metadata(target.catalog, follower.id)->filePath.data();
    if (relocate_asset(target.catalog, follower.id,
                       follower.file->virtualPath.c_str()) ==
        AssetRelocation::Relocated) {
      moved.try_emplace(follower.id, Before{from, false})
          .first->second.followed = true;
      follower.file->followed = true;
      ++work->result.relocated;
    }
  }
  // The new file at such a path gets a record of its own.
  for (const FoundFile &file : work->found) {
    const AssetMetadata *displaced = find_displaced(target, file, work);
    if (displaced != nullptr) {
      const AssetId id = displaced->assetId;
      if (put_aside(target.catalog, id, file.virtualPath)) {
        moved.try_emplace(id, Before{file.virtualPath, false});
      }
    }
  }
  for (const auto &[id, before] : moved) {
    work->relocated.push_back(
        RelocatedAsset{id, before.path,
                       find_asset_metadata(target.catalog, id)->filePath.data(),
                       !before.followed});
  }
  for (RegisteredEntry &entry : work->prior) {
    if (moved.contains(entry.id)) {
      entry.virtualPath =
          find_asset_metadata(target.catalog, entry.id)->filePath.data();
    }
  }
}

/// Gives the record `id`, at `file`'s path, the identity the file carries,
/// when it has another or none. One another asset holds is not taken: the
/// claim is reported with the others.
void take_identity(const CatalogueTarget &target, AssetId id,
                   const FoundFile &file, Registration *work) {
  const AssetMetadata *record = find_asset_metadata(target.catalog, id);
  if (!asset_ref_is_valid(file.ref) || (record->ref == file.ref)) {
    return;
  }
  work->claims.push_back(RegisteredEntry{id, file.virtualPath, file.ref});
  if (find_held(work->prior, file.ref) != nullptr) {
    return;
  }
  AssetMetadata identified = *record;
  identified.ref = file.ref;
  if (register_asset_metadata(target.catalog, identified)) {
    ++work->result.reidentified;
  }
}

/// Counts the asset at `file`'s new record, which has no identity, and names
/// it when there is something to say. That one is about to get an identity is
/// no news for an author: the cook it waits for says what became of it.
void report_unidentified(const FoundFile &file, MountRegistration *result) {
  ++(file.awaitsIdentity ? result->awaitingIdentity : result->unidentified);
  if (file.unidentifiedWhy == nullptr) {
    return;
  }
  char problem[320] = {};
  std::snprintf(problem, sizeof(problem), "asset catalog: this asset %s",
                file.unidentifiedWhy);
  core::log_path_diagnostic(file.awaitsIdentity ? core::LogLevel::Trace
                                                : core::LogLevel::Error,
                            "assets", file.virtualPath.c_str(), problem);
}

/// Adds `file`, which has no record, to the catalog as `id`.
void register_file(const CatalogueTarget &target, AssetId id,
                   const FoundFile &file, Registration *work) {
  AssetMetadata metadata{};
  metadata.assetId = id;
  metadata.typeTag = file.typeTag;
  metadata.ref = file.ref;
  write_metadata_path(&metadata.filePath, file.virtualPath.c_str());
  // The author's labels become the record's tags.
  for (std::size_t i = 0U; (file.labels != nullptr) && (i < file.labels->count);
       ++i) {
    static_cast<void>(
        asset_metadata_add_tag(&metadata, file.labels->names[i].data()));
  }
  // Whatever a cook stamp claims carries the edges it recorded; an
  // authored file has none, so the lookup finds nothing for it.
  add_cook_dependencies(*target.catalog, *target.provenance, file.relative,
                        &metadata);
  if (!register_asset_metadata(target.catalog, metadata)) {
    char problem[192] = {};
    std::snprintf(problem, sizeof(problem),
                  "asset catalog: the catalog holds its limit of %zu "
                  "records, or has no memory for more; this asset is not "
                  "catalogued",
                  target.catalog->recordLimit);
    core::log_path_diagnostic(core::LogLevel::Warning, "assets",
                              file.virtualPath.c_str(), problem);
    ++work->result.refused;
    return;
  }
  ++work->result.registered;
  work->claims.push_back(RegisteredEntry{id, file.virtualPath, file.ref});
  if (!asset_ref_is_valid(file.ref)) {
    report_unidentified(file, &work->result);
  }
}

/// Adds `file` to the catalog, or matches it with the record at its path,
/// and counts the outcome.
void catalogue_file(const CatalogueTarget &target, const FoundFile &file,
                    Registration *work) {
  const AssetId id =
      asset_id_for_path(target.catalog, file.virtualPath.c_str());
  if (id == kInvalidAssetId) {
    ++work->result.refused;
    return;
  }
  if (find_asset_metadata(target.catalog, id) == nullptr) {
    register_file(target, id, file, work);
    return;
  }
  // Labels are only added, never cleared: a record a loader registered first
  // keeps tags of its own.
  for (std::size_t i = 0U; (file.labels != nullptr) && (i < file.labels->count);
       ++i) {
    static_cast<void>(
        add_asset_tag(target.catalog, id, file.labels->names[i].data()));
  }
  if (!file.followed) {
    take_identity(target, id, file, work);
    ++work->result.alreadyKnown;
  }
}

/// Catalogues what `work` found, validates the identities claimed, against
/// each other and against what held one before, logs the outcome as `what`'s
/// and returns it. `whole` is whether the registration got to see every file.
MountRegistration finish_registration(const CatalogueTarget &target,
                                      Registration *work, bool whole,
                                      const char *what) {
  follow_moved_files(target, work);
  for (const FoundFile &file : work->found) {
    catalogue_file(target, file, work);
  }
  MountRegistration &result = work->result;
  result.duplicateRefs = report_duplicate_refs(work->claims) +
                         report_refs_held_elsewhere(work->prior, work->claims);
  result.caseCollisions = report_case_collisions(work->claims);
  result.ok = whole && (result.refused == 0U) && (result.unidentified == 0U) &&
              (result.awaitingIdentity == 0U) && (result.duplicateRefs == 0U) &&
              (result.caseCollisions == 0U);
  log_mount_summary(result, what);
  return result;
}

/// Names the folders of the mount at `mountPrefix` a walk could not read,
/// the first of them by its path: with one, others often follow.
void report_unread_folders(const char *mountPrefix,
                           const UnreadFolders &unread) {
  if (unread.empty()) {
    return;
  }
  const std::string folder =
      std::string(mountPrefix) + (unread[0].empty() ? "" : "/") + unread[0];
  char problem[256] = {};
  int length = std::snprintf(problem, sizeof(problem),
                             "asset catalog: this folder could not be read, "
                             "so what is in it is not catalogued; it may be "
                             "gone, or its path too long for this system");
  if (unread.size() > 1U) {
    std::snprintf(problem + length,
                  sizeof(problem) - static_cast<std::size_t>(length),
                  " (and %zu more)", unread.size() - 1U);
  }
  core::log_path_diagnostic(core::LogLevel::Warning, "assets", folder.c_str(),
                            problem);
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

std::string last_found_path(const AssetMetadata &record) {
  std::string path(record.filePath.data());
  // Behind it is what put_aside added, once for each time.
  while (path.ends_with('~')) {
    path.pop_back();
  }
  return path;
}

bool is_hidden_content_path(const char *relative) noexcept {
  return has_hidden_component(relative, true);
}

bool is_in_hidden_content_folder(const char *relative) noexcept {
  return has_hidden_component(relative, false);
}

MountRegistration register_mounted_assets(AssetCatalog *catalog,
                                          const char *mountPrefix,
                                          const char *osRoot,
                                          const MountWalk &how) noexcept {
  if ((catalog == nullptr) || (mountPrefix == nullptr) ||
      (mountPrefix[0] == '\0') || (osRoot == nullptr) || (osRoot[0] == '\0')) {
    return MountRegistration{};
  }

  std::error_code ec{};
  const std::filesystem::path root(osRoot);
  if (!std::filesystem::is_directory(root, ec) || ec) {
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

  const CatalogueTarget target{catalog, mountPrefix, osRoot, provenance.get(),
                               how.identified};
  Registration work{};
  work.prior = snapshot_prior_refs(catalog);
  const UnreadFolders unread = walk_content(root, [&](const WalkedPath &path) {
    if (!path.folder) {
      find_file(target, path.entry.path(), path.relative, &work);
    }
    return true;
  });
  report_unread_folders(mountPrefix, unread);
  const MountRegistration result =
      finish_registration(target, &work, unread.empty(), mountPrefix);
  if (how.relocated != nullptr) {
    *how.relocated = std::move(work.relocated);
  }
  return result;
}

MountRegistration
register_cook_outputs(AssetCatalog *catalog, const char *mountPrefix,
                      const char *osRoot, const char *stampOsPath,
                      std::vector<RelocatedAsset> *relocated) noexcept {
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

  const CatalogueTarget target{catalog, mountPrefix, osRoot, provenance.get()};
  Registration work{};
  work.prior = snapshot_prior_refs(catalog);
  // An output whose path is too long to index cannot be recorded whole.
  work.result.refused = provenance->overflowed;
  const std::filesystem::path root(osRoot);
  for (const ProvenanceIndex::Entry &entry : provenance->entries) {
    const std::filesystem::path osPath = root / entry.relativePath;
    std::error_code ec{};
    if (!std::filesystem::is_regular_file(osPath, ec) || ec) {
      // The stamp is written last, so an output it names that is not there
      // was removed since; there is nothing to catalogue.
      ++work.result.skipped;
      continue;
    }
    find_file(target, osPath, entry.relativePath, &work);
  }
  const MountRegistration result =
      finish_registration(target, &work, true, stampOsPath);
  if (relocated != nullptr) {
    *relocated = std::move(work.relocated);
  }
  return result;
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

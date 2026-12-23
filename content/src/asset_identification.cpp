// Implements identification, declared in asset_identification.h: one walk
// that sorts what it meets into folders, authored files and the sidecars
// beside them, then an identity of its own for each copy, and a sidecar for
// each that has none and need not wait.

#include "engine/content/asset_identification.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_metadata.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/content_signature.h"
#include "engine/content/content_walk.h"
#include "engine/content/cook_stamp_names.h"
#include "engine/content/known_identities.h"
#include "engine/core/file_read.h"
#include "engine/core/json.h"
#include "engine/core/vfs.h"

#include "copied_identities.h"

namespace engine::content {
namespace {

/// The largest cooked record the settings are read from.
constexpr std::size_t kMaxCookedRecordBytes = 512U * 1024U;

constexpr const char *kNoRandomNumbers =
    "was given no identity: this machine has no source of random numbers";

/// True for a path the sidecar scheme gives an identity to: the authored
/// form of a type. A cooked or derived output is made again from its
/// source, and carries its source's.
bool needs_identity(const char *path) noexcept {
  const AssetClassification classification = classify_asset_path(path);
  return classification.source && (classification.tag != AssetTypeTag::Unknown);
}

/// The object member `name` as a 32-bit integer into `*out`, which is left
/// as it is without one.
void read_member(const core::JsonParser &parser,
                 const core::JsonValue &settings, const char *name,
                 std::int32_t *out) noexcept {
  core::JsonValue field{};
  std::int64_t wide = 0;
  if (parser.get_object_field(settings, name, &field) &&
      parser.as_int64(field, &wide)) {
    *out = static_cast<std::int32_t>(wide);
  }
}

/// As read_member, for a true or false.
void read_member(const core::JsonParser &parser,
                 const core::JsonValue &settings, const char *name,
                 bool *out) noexcept {
  core::JsonValue field{};
  bool value = false;
  if (parser.get_object_field(settings, name, &field) &&
      parser.as_bool(field, &value)) {
    *out = value;
  }
}

/// The string member `name` of the cooked record `parser` holds; empty without
/// one, and for one longer than any path a record names.
std::string read_name(const core::JsonParser &parser, const char *name) {
  core::JsonValue field{};
  char text[512] = {};
  return (parser.get_object_field(*parser.root(), name, &field) &&
          parser.copy_string_strict(field, text, sizeof(text)))
             ? std::string(text)
             : std::string{};
}

/// Whether the record that `parser` holds, the one beside `output`, is of a
/// cook of `source`, by the file name its source has now (source_now).
bool record_names_source(const core::JsonParser &parser,
                         const std::filesystem::path &output,
                         const std::filesystem::path &source) {
  const std::string made = read_name(parser, "output");
  const std::string from = read_name(parser, "source");
  return std::filesystem::path(source_now(RecordedNames{made, from}, output))
             .filename() == source.filename();
}

/// Reads the settings the mesh `source` was cooked with from the record of
/// that cook, so an identity given late does not reset what its author had
/// tuned. False when it was never cooked, the record does not read, or it is
/// that of another source which cooks to the same name.
bool recover_settings_from_cooked(const std::filesystem::path &source,
                                  MeshImportSettings *out) noexcept {
  std::filesystem::path output = source;
  output.replace_extension(".mesh");
  const std::unique_ptr<char[]> text(
      new (std::nothrow) char[kMaxCookedRecordBytes]);
  std::size_t size = 0U;
  if ((text == nullptr) ||
      (core::read_whole_file((output.string() + ".cookmeta").c_str(),
                             text.get(), kMaxCookedRecordBytes,
                             &size) != core::FileReadResult::Ok)) {
    return false;
  }
  core::JsonParser parser{};
  core::JsonValue settings{};
  if (!parser.parse(text.get(), size) || (parser.root() == nullptr) ||
      !record_names_source(parser, output, source) ||
      !parser.get_object_field(*parser.root(), "importSettings", &settings)) {
    return false;
  }
  read_member(parser, settings, "meshIndex", &out->meshIndex);
  read_member(parser, settings, "primitiveIndex", &out->primitiveIndex);
  read_member(parser, settings, "upAxis", &out->upAxis);
  read_member(parser, settings, "generateNormals", &out->generateNormals);
  core::JsonValue scale{};
  if (parser.get_object_field(settings, "scaleFactor", &scale)) {
    static_cast<void>(parser.as_float(scale, &out->scaleFactor));
  }
  // A cook record names these two only when they were on, so the absence of
  // either is a cook with it off, whatever today's default.
  out->importAllPrimitives = false;
  read_member(parser, settings, "importAllPrimitives",
              &out->importAllPrimitives);
  out->primitivesAsSections = false;
  read_member(parser, settings, "primitivesAsSections",
              &out->primitivesAsSections);
  return true;
}

/// A file or folder by its path from the root, and what it adds to the root's
/// signature.
struct FoundPath final {
  std::string path{};
  std::uint64_t signature = 0U;
};

/// What a walk met, each list in path order.
struct Found final {
  /// What may need an identity.
  std::vector<FoundPath> folders{};
  std::vector<FoundPath> files{};
  std::vector<FoundPath> sidecars{};
  std::size_t skipped = 0U;
  UnreadFolders unread{};
};

bool holds(const std::vector<std::string> &sorted, const std::string &path) {
  return std::binary_search(sorted.begin(), sorted.end(), path);
}

/// Sorts what lies below `root` by what identification does with it.
Found find_candidates(const std::filesystem::path &root) {
  Found found{};
  found.unread = walk_content(root, [&found](const WalkedPath &path) {
    if (is_hidden_content_path(path.relative.c_str())) {
      return false;
    }
    const auto keep_in = [&path](std::vector<FoundPath> *list) {
      list->push_back(FoundPath{path.relative, content_signature_part(path)});
    };
    if (path.folder) {
      keep_in(&found.folders);
      return true;
    }
    if (is_asset_sidecar_path(path.relative.c_str())) {
      keep_in(&found.sidecars);
    }
    if (needs_identity(path.relative.c_str())) {
      keep_in(&found.files);
    } else {
      ++found.skipped;
    }
    return true;
  });
  for (std::vector<FoundPath> *list :
       {&found.folders, &found.files, &found.sidecars}) {
    std::sort(
        list->begin(), list->end(),
        [](const FoundPath &a, const FoundPath &b) { return a.path < b.path; });
  }
  return found;
}

/// The path of the sidecar beside `relative`; "" when it is too long for one.
std::string sidecar_path(const std::string &relative) {
  char path[1024] = {};
  static_cast<void>(asset_sidecar_path(relative.c_str(), path, sizeof(path)));
  return path;
}

/// The sidecar the walk found beside the path `relative`; nullptr for none.
const FoundPath *sidecar_of(const Found &found, const std::string &relative) {
  const std::string path = sidecar_path(relative);
  const auto at =
      std::lower_bound(found.sidecars.begin(), found.sidecars.end(), path,
                       [](const FoundPath &sidecar, const std::string &wanted) {
                         return sidecar.path < wanted;
                       });
  return ((at != found.sidecars.end()) && (at->path == path)) ? &*at : nullptr;
}

bool has_sidecar(const Found &found, const std::string &relative) {
  return sidecar_of(found, relative) != nullptr;
}

/// The folder of `relative`; "" for one in the root.
std::string folder_of(const std::string &relative) {
  const std::size_t slash = relative.rfind('/');
  return (slash == std::string::npos) ? std::string()
                                      : relative.substr(0U, slash);
}

/// The files still being written and the folders without a sidecar they are
/// in, sorted. A file is asked when it is new itself or came in a folder that
/// is: a copy brings a folder's own sidecar after all that is in it.
std::vector<std::string> find_being_written(const std::filesystem::path &root,
                                            const Found &found) {
  std::vector<std::string> written{};
  std::vector<std::string> newFolders{};
  for (const FoundPath &folder : found.folders) {
    if (holds(newFolders, folder_of(folder.path)) ||
        !has_sidecar(found, folder.path)) {
      newFolders.push_back(folder.path);
    }
  }
  for (const FoundPath &file : found.files) {
    const std::string folder = folder_of(file.path);
    if ((has_sidecar(found, file.path) && !holds(newFolders, folder)) ||
        !core::os_file_is_being_written((root / file.path).string().c_str())) {
      continue;
    }
    written.push_back(file.path);
    for (std::string in = folder; !in.empty(); in = folder_of(in)) {
      written.push_back(in);
    }
  }
  std::sort(written.begin(), written.end());
  return written;
}

/// Why no sidecar was written for a path; nullptr when one is there now, whose
/// identity goes into `given` when it is new.
const char *identify(const std::string &osPath, bool folder, AssetGuid *given,
                     Identification *result) noexcept {
  AssetSidecar existing{};
  switch (read_asset_sidecar(osPath.c_str(), &existing)) {
  case SidecarReadResult::Ok:
    ++result->alreadyIdentified;
    return nullptr;
  case SidecarReadResult::Unreadable:
  case SidecarReadResult::Malformed:
    return "has a sidecar that cannot be read; repair it, or delete it for a "
           "new identity nothing refers to yet";
  case SidecarReadResult::Absent:
    break;
  }
  AssetSidecar sidecar{};
  sidecar.guid = generate_asset_guid();
  if (!asset_guid_is_valid(sidecar.guid)) {
    return kNoRandomNumbers;
  }
  sidecar.folder = folder;
  sidecar.hasMeshImport =
      !folder &&
      (classify_asset_path(osPath.c_str()).tag == AssetTypeTag::Mesh) &&
      recover_settings_from_cooked(osPath, &sidecar.meshImport);
  switch (create_asset_sidecar(osPath.c_str(), sidecar)) {
  case SidecarCreateResult::Created:
    ++result->created;
    *given = sidecar.guid;
    return nullptr;
  case SidecarCreateResult::AlreadyThere:
    ++result->alreadyIdentified;
    return nullptr;
  case SidecarCreateResult::Failed:
    break;
  }
  return "was given no identity: its sidecar could not be written";
}

/// The folders either walk could not read, by OS path, each once.
std::vector<std::string> unread_folders(const std::filesystem::path &root,
                                        const UnreadFolders &walked,
                                        const UnreadFolders &indexed) {
  UnreadFolders all = walked;
  all.insert(all.end(), indexed.begin(), indexed.end());
  std::sort(all.begin(), all.end());
  all.erase(std::unique(all.begin(), all.end()), all.end());
  std::vector<std::string> paths{};
  for (const std::string &folder : all) {
    paths.push_back(folder.empty() ? root.string() : (root / folder).string());
  }
  return paths;
}

/// One identify_assets.
struct Run final {
  std::filesystem::path root{};
  ExistingSidecars existing = ExistingSidecars::Trust;
  Found found{};
  /// What find_being_written found.
  std::vector<std::string> beingWritten{};
  ProvenanceIndex cooked{};
  /// What the sidecars hold, for a caller that keeps it.
  KnownIdentities now{};
  Identification result{};
};

/// What the sidecar beside `relative` adds to the root's signature as it is
/// now.
std::uint64_t signature_beside(const Run &run, const std::string &relative) {
  return content_signature_part(run.root.string().c_str(),
                                sidecar_path(relative).c_str());
}

/// identify() for what was found, keeping what a sidecar it wrote holds and
/// adds to the root's signature, and listing a failure.
void identify_below(Run *run, const FoundPath &found, bool folder) {
  std::string osPath = (run->root / found.path).string();
  AssetGuid given{};
  const char *why = identify(osPath, folder, &given, &run->result);
  if (asset_guid_is_valid(given)) {
    const std::uint64_t sidecar = signature_beside(*run, found.path);
    run->result.signature += sidecar;
    run->now.push_back(
        KnownIdentity{found.path, given, found.signature + sidecar});
  }
  if (why != nullptr) {
    run->result.failures.push_back(
        IdentificationFailure{std::move(osPath), why});
  }
}

/// What the sidecars below a root hold, and what they held the last time where
/// they cannot be looked at now; each in the order of its paths.
struct HeldIdentities final {
  KnownIdentities present{};
  KnownIdentities unread{};
};

/// Reads the identities of what the walk met, from `known` where neither it
/// nor its sidecar has changed since.
HeldIdentities read_identities(const Run &run, const KnownIdentities &known) {
  HeldIdentities held{};
  const auto read = [&run, &known, &held](const FoundPath &found) {
    const FoundPath *sidecar = sidecar_of(run.found, found.path);
    if ((sidecar == nullptr) ||
        is_in_unread_folder(run.found.unread, found.path)) {
      return;
    }
    const std::uint64_t signature = found.signature + sidecar->signature;
    const KnownIdentity *was = find_known_identity(known, found.path);
    if ((was != nullptr) && (was->signature == signature)) {
      held.present.push_back(*was);
      return;
    }
    const AssetGuid guid =
        asset_sidecar_guid((run.root / found.path).string().c_str());
    if (asset_guid_is_valid(guid)) {
      held.present.push_back(KnownIdentity{found.path, guid, signature});
    } else if (was != nullptr) {
      held.unread.push_back(*was);
    }
  };
  std::for_each(run.found.folders.begin(), run.found.folders.end(), read);
  std::for_each(run.found.files.begin(), run.found.files.end(), read);
  std::copy_if(known.begin(), known.end(), std::back_inserter(held.unread),
               [&run](const KnownIdentity &was) {
                 return is_in_unread_folder(run.found.unread, was.path);
               });
  sort_known_identities(&held.present);
  sort_known_identities(&held.unread);
  return held;
}

/// Gives `copy` an identity of its own in the place of `held`, the one its
/// sidecar came with. False, listing why, when that could not be written.
bool give_own_identity(Run *run, const CopiedIdentity &copy,
                       KnownIdentity *held) {
  std::string osPath = (run->root / copy.path).string();
  const std::uint64_t before = signature_beside(*run, copy.path);
  const AssetGuid own =
      asset_guid_is_valid(copy.former) ? copy.former : generate_asset_guid();
  if (!asset_guid_is_valid(own) ||
      !replace_asset_sidecar_guid(osPath.c_str(), own)) {
    run->result.failures.push_back(IdentificationFailure{
        std::move(osPath),
        asset_guid_is_valid(own)
            ? "has the identity of what it was copied of: its sidecar could "
              "not be written"
            : kNoRandomNumbers});
    return false;
  }
  const std::uint64_t change = signature_beside(*run, copy.path) - before;
  run->result.signature += change;
  held->guid = own;
  held->signature += change;
  run->result.copies.push_back(IdentifiedCopy{copy.path, copy.original});
  return true;
}

/// Gives each copy an identity of its own, and keeps what the sidecars hold
/// then. Of one that still has another's, what its path had before is kept, so
/// the next time finds it a copy again.
void part_copies(Run *run, const KnownIdentities &known) {
  HeldIdentities held = read_identities(*run, known);
  CopiedIdentities told =
      find_copied_identities(known, held.present, held.unread);
  std::vector<std::string> left = std::move(told.untold);
  for (const CopiedIdentity &copy : told.copies) {
    const std::ptrdiff_t at =
        find_known_identity(held.present, copy.path) - held.present.data();
    const bool waits = holds(run->beingWritten, copy.path);
    run->result.beingWritten += waits ? 1U : 0U;
    if (waits || !give_own_identity(run, copy, held.present.data() + at)) {
      left.push_back(copy.path);
    }
  }
  std::sort(left.begin(), left.end());
  for (const KnownIdentity &identity : held.present) {
    const KnownIdentity *kept = holds(left, identity.path)
                                    ? find_known_identity(known, identity.path)
                                    : &identity;
    if (kept != nullptr) {
      run->now.push_back(*kept);
    }
  }
  run->now.insert(run->now.end(), held.unread.begin(), held.unread.end());
}

/// Gives what was found an identity unless it has one, waits, or is where not
/// everything could be read.
void give(Run *run, const FoundPath &found, bool folder) {
  if (is_in_unread_folder(run->found.unread, found.path) ||
      is_in_unread_folder(run->cooked.unread, found.path)) {
    return;
  }
  const bool identified = has_sidecar(run->found, found.path);
  if (identified && (run->existing == ExistingSidecars::Trust)) {
    ++run->result.alreadyIdentified;
  } else if (!identified && holds(run->beingWritten, found.path)) {
    ++run->result.beingWritten;
  } else {
    identify_below(run, found, folder);
  }
}

/// give() for a file, unless a cook made it or may have.
void give_file(Run *run, const FoundPath &file) {
  // A file a cook stamp names, such as a model prefab, is that cook's
  // output: its identity is the stamp's, and a sidecar would give it a
  // second one. The stamp lies in the output's own folder or above it.
  if (find_provenance_entry(run->cooked, file.path.c_str()) != nullptr) {
    ++run->result.skipped;
    return;
  }
  const DocumentMaker maker =
      has_sidecar(run->found, file.path)
          ? DocumentMaker::Author
          : document_maker(run->cooked, run->root.string().c_str(),
                           file.path.c_str());
  switch (maker) {
  case DocumentMaker::Author:
    give(run, file, false);
    break;
  case DocumentMaker::UnfinishedCook:
    ++run->result.awaitingCook;
    break;
  case DocumentMaker::FormerCook:
    ++run->result.formerCook;
    break;
  }
}

} // namespace

Identification identify_assets(const char *osRoot, ExistingSidecars existing,
                               KnownIdentities *known) noexcept {
  if ((osRoot == nullptr) || (osRoot[0] == '\0')) {
    return {};
  }
  Run run{};
  run.root = osRoot;
  run.existing = existing;
  run.found = find_candidates(run.root);
  run.beingWritten = find_being_written(run.root, run.found);
  const bool rootRead = !read_no_root(run.found.unread);
  // The copies first: a stamp copied with a model is told from the model's own
  // by the identity of the model beside it.
  if ((known != nullptr) && rootRead) {
    part_copies(&run, *known);
  }
  run.result.walked =
      build_provenance_index(osRoot, "", &run.cooked) && rootRead;
  run.result.unread =
      unread_folders(run.root, run.found.unread, run.cooked.unread);
  run.result.skipped = run.found.skipped;
  for (const FoundPath &folder : run.found.folders) {
    give(&run, folder, true);
  }
  for (const FoundPath &file : run.found.files) {
    give_file(&run, file);
  }
  if ((known != nullptr) && run.result.walked) {
    sort_known_identities(&run.now);
    *known = std::move(run.now);
  }
  return std::move(run.result);
}

} // namespace engine::content

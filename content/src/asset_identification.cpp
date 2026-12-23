// Implements identification, declared in asset_identification.h: one walk
// that sorts what it meets into folders, authored files and the sidecars
// beside them, then a sidecar for each that has none and need not wait.

#include "engine/content/asset_identification.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <new>
#include <string>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_metadata.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/content_signature.h"
#include "engine/content/content_walk.h"
#include "engine/content/cook_stamp_names.h"
#include "engine/core/file_read.h"
#include "engine/core/json.h"
#include "engine/core/vfs.h"

namespace engine::content {
namespace {

/// The largest cooked record the settings are read from.
constexpr std::size_t kMaxCookedRecordBytes = 512U * 1024U;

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

/// What a walk met, each by its path from the root and each list in path
/// order.
struct Found final {
  /// What may need an identity.
  std::vector<std::string> folders{};
  std::vector<std::string> files{};
  std::vector<std::string> sidecars{};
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
    if (path.folder) {
      found.folders.push_back(path.relative);
      return true;
    }
    if (is_asset_sidecar_path(path.relative.c_str())) {
      found.sidecars.push_back(path.relative);
    }
    if (needs_identity(path.relative.c_str())) {
      found.files.push_back(path.relative);
    } else {
      ++found.skipped;
    }
    return true;
  });
  std::sort(found.folders.begin(), found.folders.end());
  std::sort(found.files.begin(), found.files.end());
  std::sort(found.sidecars.begin(), found.sidecars.end());
  return found;
}

/// True when the walk found a sidecar beside the path `relative`.
bool has_sidecar(const Found &found, const std::string &relative) {
  char sidecar[1024] = {};
  return asset_sidecar_path(relative.c_str(), sidecar, sizeof(sidecar)) &&
         holds(found.sidecars, sidecar);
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
  for (const std::string &folder : found.folders) {
    if (holds(newFolders, folder_of(folder)) || !has_sidecar(found, folder)) {
      newFolders.push_back(folder);
    }
  }
  for (const std::string &file : found.files) {
    const std::string folder = folder_of(file);
    if ((has_sidecar(found, file) && !holds(newFolders, folder)) ||
        !core::os_file_is_being_written((root / file).string().c_str())) {
      continue;
    }
    written.push_back(file);
    for (std::string in = folder; !in.empty(); in = folder_of(in)) {
      written.push_back(in);
    }
  }
  std::sort(written.begin(), written.end());
  return written;
}

/// Why no sidecar was written for a path; nullptr when one is there now.
const char *identify(const std::string &osPath, bool folder,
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
    return "was given no identity: this machine has no source of random "
           "numbers";
  }
  sidecar.folder = folder;
  sidecar.hasMeshImport =
      !folder &&
      (classify_asset_path(osPath.c_str()).tag == AssetTypeTag::Mesh) &&
      recover_settings_from_cooked(osPath, &sidecar.meshImport);
  switch (create_asset_sidecar(osPath.c_str(), sidecar)) {
  case SidecarCreateResult::Created:
    ++result->created;
    return nullptr;
  case SidecarCreateResult::AlreadyThere:
    ++result->alreadyIdentified;
    return nullptr;
  case SidecarCreateResult::Failed:
    break;
  }
  return "was given no identity: its sidecar could not be written";
}

/// identify() for the path `relative` below `root`, counting what a sidecar
/// it wrote adds to the root's signature, and listing a failure.
void identify_below(const std::filesystem::path &root,
                    const std::string &relative, bool folder,
                    Identification *result) {
  std::string osPath = (root / relative).string();
  const std::size_t createdBefore = result->created;
  const char *why = identify(osPath, folder, result);
  char sidecar[1024] = {};
  if ((result->created != createdBefore) &&
      asset_sidecar_path(relative.c_str(), sidecar, sizeof(sidecar))) {
    result->signature += content_signature_part(root.string().c_str(), sidecar);
  }
  if (why != nullptr) {
    result->failures.push_back(IdentificationFailure{std::move(osPath), why});
  }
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

} // namespace

Identification identify_assets(const char *osRoot,
                               ExistingSidecars existing) noexcept {
  Identification result{};
  if ((osRoot == nullptr) || (osRoot[0] == '\0')) {
    return result;
  }
  const std::filesystem::path root(osRoot);
  const Found found = find_candidates(root);
  const std::vector<std::string> beingWritten = find_being_written(root, found);
  // A file a cook stamp names, such as a model prefab, is that cook's
  // output: its identity is the stamp's, and a sidecar would give it a
  // second one. The stamp lies in the output's own folder or above it.
  ProvenanceIndex cooked{};
  result.walked = build_provenance_index(osRoot, "", &cooked) &&
                  !read_no_root(found.unread);
  result.unread = unread_folders(root, found.unread, cooked.unread);
  result.skipped = found.skipped;
  const auto give = [&](const std::string &relative, bool folder) {
    if (is_in_unread_folder(found.unread, relative) ||
        is_in_unread_folder(cooked.unread, relative)) {
      return;
    }
    const bool identified = has_sidecar(found, relative);
    if (identified && (existing == ExistingSidecars::Trust)) {
      ++result.alreadyIdentified;
    } else if (!identified && holds(beingWritten, relative)) {
      ++result.beingWritten;
    } else {
      identify_below(root, relative, folder, &result);
    }
  };
  for (const std::string &folder : found.folders) {
    give(folder, true);
  }
  for (const std::string &file : found.files) {
    if (find_provenance_entry(cooked, file.c_str()) != nullptr) {
      ++result.skipped;
      continue;
    }
    const DocumentMaker maker =
        has_sidecar(found, file) ? DocumentMaker::Author
                                 : document_maker(cooked, osRoot, file.c_str());
    switch (maker) {
    case DocumentMaker::Author:
      give(file, false);
      break;
    case DocumentMaker::UnfinishedCook:
      ++result.awaitingCook;
      break;
    case DocumentMaker::FormerCook:
      ++result.formerCook;
      break;
    }
  }
  return result;
}

} // namespace engine::content

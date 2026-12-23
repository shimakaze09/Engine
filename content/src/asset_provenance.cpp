// Implements the cooked-output provenance index by reading the SOURCE_GUID,
// ASSET and DEP_HASH lines the cook writes into every stamp, and who made a
// file that no stamp lists, by the cooks of the models it is named after.

#include "engine/content/asset_provenance.h"
#include "engine/content/cook_contract.h"
#include "engine/content/cook_stamp_names.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/content/content_walk.h"
#include "engine/content/document_mark.h"
#include "engine/core/file_read.h"
#include "engine/core/logging.h"
#include "engine/core/nothrow_buffer.h"
#include "engine/core/string_util.h"
#include "engine/core/vfs.h"

namespace engine::content {
namespace {

/// A stamp's dependency run in the index.
struct DependencyRun final {
  std::uint32_t first = 0U;
  std::uint32_t count = 0U;
};

/// The root an index's paths are relative to, and every file a walk of it
/// met, by its path from there, sorted; none for an index of one stamp.
struct IndexRoot final {
  std::filesystem::path path{};
  const char *mountPrefix = nullptr;
  std::vector<std::string> files{};
};

/// A stamp by where it is: its own folder, and that folder's path from the
/// root when a walk met it.
struct StampPlace final {
  std::filesystem::path directory{};
  std::filesystem::path folder{};
};

/// The outputs one stamp lists, among an index's entries.
struct StampedSet final {
  /// The folder the stamp is in, by its path from the root; "" for the root.
  std::string folder{};
  /// The asset the output is that the stamp is beside; nil for none.
  AssetRef primary{};
  std::size_t first = 0U;
  std::size_t count = 0U;
  /// As ProvenanceIndex::Entry's.
  bool renamed = false;
};

/// Records one output; counts one whose path is too long rather than
/// silently dropping it, so a walk that outgrew the index says so.
void record(ProvenanceIndex *index, ProvenanceIndex::Entry entry) noexcept {
  if (entry.relativePath.size() >= ProvenanceIndex::kMaxPathLength) {
    ++index->overflowed;
    return;
  }
  index->entries.push_back(std::move(entry));
}

/// The next line of the stamp text, advancing `cursor`.
std::string next_line(const char *&cursor, const char *end) {
  const char *lineEnd = static_cast<const char *>(
      std::memchr(cursor, '\n', static_cast<std::size_t>(end - cursor)));
  const char *const stop = (lineEnd != nullptr) ? lineEnd : end;
  std::string line(cursor, static_cast<std::size_t>(stop - cursor));
  cursor = (lineEnd != nullptr) ? (lineEnd + 1) : end;
  if (!line.empty() && (line.back() == '\r')) {
    line.pop_back();
  }
  return line;
}

/// Takes the identity of the cook's source from `line`, a stamp's, nil when it
/// does not parse; false, with `guid` as it was, for any other line.
bool take_source_guid(const std::string &line, AssetGuid *guid) noexcept {
  if (line.compare(0U, 12U, "SOURCE_GUID ") != 0) {
    return false;
  }
  static_cast<void>(parse_asset_guid(line.c_str() + 12U, guid));
  return true;
}

/// `path`, relative to the stamp, as a path under `root`, spelled as the
/// disk spells it; empty for none, or one that resolves outside it. A file the
/// walk met under the stamp's own spelling is one already. Any other, such as
/// an image a glTF names in other letters than its file has, is looked up on
/// the disk, which takes far longer than all the rest.
std::string rebase_onto_root(const StampPlace &stamp, const std::string &path,
                             const IndexRoot &root) {
  if (path.empty()) {
    return path;
  }
  const std::string met =
      (stamp.folder / path).lexically_normal().generic_string();
  if (std::binary_search(root.files.begin(), root.files.end(), met)) {
    return met;
  }
  std::error_code ec{};
  const std::filesystem::path joined =
      (stamp.directory / path).lexically_normal();
  const std::filesystem::path relative =
      std::filesystem::relative(joined, root.path, ec);
  const std::string generic = relative.generic_string();
  if (ec || generic.empty() || (generic.compare(0U, 2U, "..") == 0)) {
    return std::string();
  }
  return generic;
}

/// Appends the files the stamp's DEP_HASH lines name, as the catalog names
/// them under the root's mount prefix; none without one.
DependencyRun read_dependencies(const char *text, std::size_t size,
                                const StampPlace &stamp, const IndexRoot &root,
                                ProvenanceIndex *index) {
  DependencyRun run{static_cast<std::uint32_t>(index->dependencies.size()), 0U};
  if ((root.mountPrefix == nullptr) || (root.mountPrefix[0] == '\0')) {
    return run;
  }
  const char *cursor = text;
  const char *const end = text + size;
  while (cursor < end) {
    // "DEP_HASH <16 hex content hash> <path relative to the stamp>".
    const std::string line = next_line(cursor, end);
    if ((line.compare(0U, 9U, "DEP_HASH ") != 0) || (line.size() < 27U) ||
        (line[25U] != ' ')) {
      continue;
    }
    const std::string relative =
        rebase_onto_root(stamp, line.substr(26U), root);
    if (relative.empty()) {
      continue;
    }
    std::string virtualPath = std::string(root.mountPrefix) + "/" + relative;
    if (!path_key_is_valid(make_path_key(virtualPath.c_str()))) {
      continue;
    }
    index->dependencies.push_back(std::move(virtualPath));
    ++run.count;
  }
  return run;
}

/// An output its cook gave an identity, as the stamp lists it.
struct StampedAsset final {
  AssetRef ref{};
  /// Relative to the stamp.
  std::string path{};
};

/// The outputs the ASSET lines of the stamp `text` give an identity. One
/// before a readable SOURCE_GUID names no producer, so it gives none.
std::vector<StampedAsset> read_assets(const char *text, std::size_t size) {
  std::vector<StampedAsset> assets{};
  AssetGuid source{};
  const char *cursor = text;
  const char *const end = text + size;
  while (cursor < end) {
    // "ASSET <16 hex local id> <path relative to the stamp>".
    const std::string line = next_line(cursor, end);
    std::uint64_t localId = 0U;
    if (!take_source_guid(line, &source) && asset_guid_is_valid(source) &&
        (line.compare(0U, 6U, "ASSET ") == 0) && (line.size() >= 24U) &&
        parse_asset_local_id(line.c_str() + 6U, 16U, &localId) &&
        (line[22U] == ' ')) {
      assets.push_back(
          StampedAsset{AssetRef{source, localId}, line.substr(23U)});
    }
  }
  return assets;
}

/// Reads one stamp's provenance lines into the index, and what they are of
/// into `out`; false, adding nothing, when the stamp cannot be read. `folder`
/// is its folder's path from the root when a walk met it.
bool read_stamp(const std::filesystem::path &stampPath,
                const std::filesystem::path &folder, const IndexRoot &root,
                ProvenanceIndex *index, StampedSet *out) noexcept {
  core::NothrowBuffer<char> text{};
  std::size_t size = 0U;
  if (core::read_whole_file(stampPath.string().c_str(), &text, &size) !=
      core::FileReadResult::Ok) {
    return false;
  }

  // Paths are recorded relative to the stamp's own directory, so they
  // are rebased onto the index's root here.
  const StampPlace stamp{stampPath.parent_path(), folder};
  // Every output of the cook shares the files it read; read them first,
  // since the stamp lists them before or after its outputs as it likes.
  const DependencyRun run =
      read_dependencies(text.data(), size, stamp, root, index);

  const std::string output = stampPath.stem().string();
  const StampedNames names(stampPath.parent_path() / output,
                           std::string_view(text.data(), size));
  out->folder = folder.generic_string();
  out->first = index->entries.size();
  out->renamed = names.renamed();
  for (const StampedAsset &asset : read_assets(text.data(), size)) {
    if (core::equals_ignoring_case(names.now(asset.path).c_str(),
                                   output.c_str())) {
      out->primary = asset.ref;
    }
    std::string relative =
        rebase_onto_root(stamp, names.find(asset.path), root);
    if (!relative.empty()) {
      record(index,
             ProvenanceIndex::Entry{std::move(relative), asset.ref, run.first,
                                    run.count, names.renamed()});
    }
  }
  out->count = index->entries.size() - out->first;
  return true;
}

/// Whether a cook leaves a stamp at `relative` that gives what it lists an
/// identity: beside a file the runtime loads. "hero.mesh - Copy.cookstamp",
/// as a file manager calls a copy, is none.
bool is_asset_stamp(std::string_view relative) {
  const std::string_view suffix(kCookStampSuffix);
  if (!relative.ends_with(suffix)) {
    return false;
  }
  relative.remove_suffix(suffix.size());
  return asset_is_runtime_form(
      classify_asset_path(std::string(relative).c_str()));
}

/// Empties the index for a fresh build.
void reset_index(ProvenanceIndex *index) noexcept {
  index->entries.clear();
  index->dependencies.clear();
  index->overflowed = 0U;
  index->unread.clear();
}

/// The identities of the models in the folders of a root, by their sidecars.
/// Each folder is looked at once.
class FolderModels final {
public:
  explicit FolderModels(const IndexRoot &root) noexcept : m_root(root) {}

  /// Whether the source of the identity `guid` lies in `folder` itself.
  bool holds(const std::string &folder, const AssetGuid &guid) {
    const auto [at, added] = m_models.try_emplace(folder);
    if (added) {
      at->second = models_in(folder);
    }
    return std::any_of(
        at->second.begin(), at->second.end(),
        [&guid](const AssetGuid &model) { return model == guid; });
  }

private:
  std::vector<AssetGuid> models_in(const std::string &folder) const {
    const std::string prefix = folder.empty() ? folder : (folder + "/");
    std::vector<AssetGuid> models{};
    for (auto file =
             std::lower_bound(m_root.files.begin(), m_root.files.end(), prefix);
         (file != m_root.files.end()) && file->starts_with(prefix); ++file) {
      const AssetClassification type = classify_asset_path(file->c_str());
      if (type.source && (type.tag == AssetTypeTag::Mesh) &&
          (file->find('/', prefix.size()) == std::string::npos)) {
        models.push_back(
            asset_sidecar_guid((m_root.path / *file).string().c_str()));
      }
    }
    return models;
  }

  const IndexRoot &m_root;
  std::map<std::string, std::vector<AssetGuid>> m_models{};
};

/// Moves the sets of `same` that `owns` accepts to its front and takes the
/// others off, onto `copies`; leaves it as it is when there are none it does.
template <typename Owns>
void split_off_copies(std::vector<const StampedSet *> *same,
                      std::vector<const StampedSet *> *copies,
                      const Owns &owns) {
  const auto rest = std::stable_partition(same->begin(), same->end(), owns);
  if (rest != same->begin()) {
    copies->insert(copies->end(), rest, same->end());
    same->erase(rest, same->end());
  }
}

/// Those of `sets` that are copies of another (build_provenance_index). A
/// source cooked a second time by hand has two sets, each of assets of its own.
std::vector<const StampedSet *>
find_copies(const IndexRoot &root, const std::vector<StampedSet> &sets) {
  std::vector<const StampedSet *> ordered{};
  for (const StampedSet &set : sets) {
    if (asset_ref_is_valid(set.primary)) {
      ordered.push_back(&set);
    }
  }
  std::stable_sort(ordered.begin(), ordered.end(),
                   [](const StampedSet *a, const StampedSet *b) {
                     return asset_ref_precedes(a->primary, b->primary);
                   });
  FolderModels models(root);
  std::vector<const StampedSet *> copies{};
  for (auto first = ordered.begin(); first != ordered.end();) {
    const auto last =
        std::find_if(first, ordered.end(), [first](const StampedSet *set) {
          return !(set->primary == (*first)->primary);
        });
    std::vector<const StampedSet *> same(first, last);
    first = last;
    if (same.size() > 1U) {
      split_off_copies(&same, &copies, [&models](const StampedSet *set) {
        return models.holds(set->folder, set->primary.guid);
      });
      split_off_copies(&same, &copies,
                       [](const StampedSet *set) { return !set->renamed; });
    }
  }
  return copies;
}

/// Drops the outputs of the copies among `sets`, read from `root`.
void drop_copies(ProvenanceIndex *index, const IndexRoot &root,
                 const std::vector<StampedSet> &sets) {
  std::vector<const StampedSet *> copies = find_copies(root, sets);
  // The last first, so the places of the others still hold.
  std::sort(copies.begin(), copies.end(),
            [](const StampedSet *a, const StampedSet *b) {
              return a->first > b->first;
            });
  for (const StampedSet *copy : copies) {
    const auto first =
        index->entries.begin() + static_cast<std::ptrdiff_t>(copy->first);
    index->entries.erase(first,
                         first + static_cast<std::ptrdiff_t>(copy->count));
  }
}

/// Sorts the index's outputs by path, so a lookup bisects rather than
/// scanning every output the stamps named, and says how many paths were
/// too long to record.
void finish_index(ProvenanceIndex *index) noexcept {
  std::sort(
      index->entries.begin(), index->entries.end(),
      [](const ProvenanceIndex::Entry &lhs, const ProvenanceIndex::Entry &rhs) {
        return lhs.relativePath < rhs.relativePath;
      });
  if (index->overflowed > 0U) {
    char message[192] = {};
    std::snprintf(message, sizeof(message),
                  "asset provenance: %zu cooked output path(s) are too long "
                  "to record; those assets will report as unidentified",
                  index->overflowed);
    core::log_message(core::LogLevel::Error, "assets", message);
  }
}

/// A file no stamp lists.
struct UnlistedFile final {
  const ProvenanceIndex &index;
  std::filesystem::path root{};
  /// Its path below the root.
  std::string relative{};
  /// What it holds as a document, once that was read.
  std::optional<DocumentFile> document{};

  bool exists(const std::string &below) const {
    return core::os_file_exists((root / below).string().c_str());
  }
};

/// What a cook's outputs are named after when one of them is at `relative`,
/// longest first, each as a path below the root: what comes before each dot
/// of its name, since either part of "<stem>.<sub-name>" may hold more.
std::vector<std::string> stems_of(const std::string &relative) {
  const std::size_t slash = relative.rfind('/');
  const std::size_t name = (slash == std::string::npos) ? 0U : (slash + 1U);
  std::vector<std::string> stems{};
  for (std::size_t dot = relative.rfind('.');
       (dot != std::string::npos) && (dot > name);
       dot = relative.rfind('.', dot - 1U)) {
    stems.push_back(relative.substr(0U, dot));
  }
  return stems;
}

/// Whether something the cook of the source `guid` made is there.
bool is_cooked(const UnlistedFile &file, const AssetGuid &guid) {
  const std::vector<ProvenanceIndex::Entry> &entries = file.index.entries;
  return asset_guid_is_valid(guid) &&
         std::any_of(entries.begin(), entries.end(),
                     [&file, &guid](const ProvenanceIndex::Entry &entry) {
                       return (entry.ref.guid == guid) &&
                              file.exists(entry.relativePath);
                     });
}

/// The identities of the models at `stem` whose cook made something that is
/// there. None when a cook of that name has not finished: one that was
/// stopped part way, or that of a model none of whose outputs are there.
std::optional<std::vector<AssetGuid>> finished_cooks(const UnlistedFile &file,
                                                     const std::string &stem) {
  const AssetTypeDescriptor &model = asset_type_descriptor(AssetTypeTag::Mesh);
  if (file.exists(stem + model.cookedSuffixes[0] + kCookJournalSuffix)) {
    return std::nullopt;
  }
  std::vector<AssetGuid> cooked{};
  bool uncooked = false;
  for (std::size_t i = 0U; i < model.sourceSuffixCount; ++i) {
    const std::string source = stem + model.sourceSuffixes[i];
    if (!file.exists(source)) {
      continue;
    }
    AssetSidecar sidecar{};
    static_cast<void>(
        read_asset_sidecar((file.root / source).string().c_str(), &sidecar));
    if (is_cooked(file, sidecar.guid)) {
      cooked.push_back(sidecar.guid);
    } else {
      uncooked = true;
    }
  }
  // Of two models with one name only the first is cooked under it.
  return (uncooked && cooked.empty()) ? std::nullopt : std::optional(cooked);
}

/// Whether the document is as a cook of the source `guid`, whose outputs are
/// named after `stem`, wrote it.
bool is_marked(UnlistedFile *file, const std::string &stem,
               const AssetGuid &guid) {
  if (!asset_guid_is_valid(guid)) {
    return false;
  }
  if (!file->document.has_value()) {
    file->document = read_document_file((file->root / file->relative).string());
  }
  const std::string base = std::filesystem::path(stem).filename().string();
  return mark_holds(*file->document, document_origin(DocumentSource{guid, base},
                                                     file->relative));
}

/// Who made the document, if what its name starts with is what a cook named
/// its outputs after.
DocumentMaker maker_under(UnlistedFile *file, const std::string &stem) {
  std::optional<std::vector<AssetGuid>> cooks = finished_cooks(*file, stem);
  if (!cooks.has_value()) {
    return DocumentMaker::UnfinishedCook;
  }
  // A model given another name keeps cooking to the one its outputs have.
  const std::string mesh =
      stem + asset_type_descriptor(AssetTypeTag::Mesh).cookedSuffixes[0];
  cooks->push_back(provenance_for_output(file->index, mesh.c_str()).guid);
  return std::any_of(cooks->begin(), cooks->end(),
                     [file, &stem](const AssetGuid &guid) {
                       return is_marked(file, stem, guid);
                     })
             ? DocumentMaker::FormerCook
             : DocumentMaker::Author;
}

} // namespace

bool build_provenance_index(const char *osRoot, const char *mountPrefix,
                            ProvenanceIndex *out) noexcept {
  if ((osRoot == nullptr) || (osRoot[0] == '\0') || (out == nullptr)) {
    return false;
  }
  reset_index(out);

  IndexRoot root{osRoot, mountPrefix, {}};
  std::vector<std::string> stamps{};
  out->unread = walk_content(root.path, [&](const WalkedPath &path) {
    if (!path.folder) {
      root.files.push_back(path.relative);
      if (is_asset_stamp(path.relative)) {
        stamps.push_back(path.relative);
      }
    }
    return true;
  });
  std::sort(root.files.begin(), root.files.end());
  std::vector<StampedSet> sets{};
  sets.reserve(stamps.size());
  for (const std::string &stamp : stamps) {
    // A stamp that cannot be read is skipped: its outputs report as
    // unidentified in the walk rather than being guessed at.
    StampedSet set{};
    if (read_stamp(root.path / stamp,
                   std::filesystem::path(stamp).parent_path(), root, out,
                   &set)) {
      sets.push_back(std::move(set));
    }
  }
  drop_copies(out, root, sets);
  finish_index(out);
  return !read_no_root(out->unread);
}

bool index_cook_stamp(const char *stampOsPath, const char *osRoot,
                      const char *mountPrefix, ProvenanceIndex *out) noexcept {
  if ((stampOsPath == nullptr) || (stampOsPath[0] == '\0') ||
      (osRoot == nullptr) || (osRoot[0] == '\0') || (out == nullptr)) {
    return false;
  }
  reset_index(out);
  StampedSet set{};
  if (!read_stamp(stampOsPath, {}, IndexRoot{osRoot, mountPrefix, {}}, out,
                  &set)) {
    return false;
  }
  finish_index(out);
  return true;
}

const ProvenanceIndex::Entry *
find_provenance_entry(const ProvenanceIndex &index,
                      const char *relativePath) noexcept {
  if (relativePath == nullptr) {
    return nullptr;
  }
  const auto found = std::lower_bound(
      index.entries.begin(), index.entries.end(), relativePath,
      [](const ProvenanceIndex::Entry &entry, const char *wanted) {
        return std::strcmp(entry.relativePath.c_str(), wanted) < 0;
      });
  if ((found == index.entries.end()) ||
      (std::strcmp(found->relativePath.c_str(), relativePath) != 0)) {
    return nullptr;
  }
  return &*found;
}

AssetRef provenance_for_output(const ProvenanceIndex &index,
                               const char *relativePath) noexcept {
  const ProvenanceIndex::Entry *entry =
      find_provenance_entry(index, relativePath);
  return (entry != nullptr) ? entry->ref : AssetRef{};
}

AssetGuid cook_stamp_source(const char *stampOsPath) noexcept {
  core::NothrowBuffer<char> text{};
  std::size_t size = 0U;
  AssetGuid guid{};
  if (core::read_whole_file(stampOsPath, &text, &size) !=
      core::FileReadResult::Ok) {
    return guid;
  }
  const char *cursor = text.data();
  const char *const end = cursor + size;
  while ((cursor < end) && !take_source_guid(next_line(cursor, end), &guid)) {
  }
  return guid;
}

DocumentMaker document_maker(const ProvenanceIndex &index, const char *osRoot,
                             const char *relativePath) noexcept {
  const AssetTypeTag tag = classify_asset_path(relativePath).tag;
  const bool prefab = tag == AssetTypeTag::Prefab;
  if ((osRoot == nullptr) || (!prefab && (tag != AssetTypeTag::Material))) {
    return DocumentMaker::Author;
  }
  UnlistedFile file{index, osRoot, relativePath, {}};
  std::vector<std::string> stems = stems_of(file.relative);
  if (prefab) {
    // The name adds nothing but the suffix to its model's.
    stems.resize(std::min<std::size_t>(stems.size(), 1U));
  } else if (!stems.empty()) {
    // A material's own name is between the two.
    stems.erase(stems.begin());
  }
  for (const std::string &stem : stems) {
    const DocumentMaker maker = maker_under(&file, stem);
    if (maker != DocumentMaker::Author) {
      return maker;
    }
  }
  return DocumentMaker::Author;
}

bool output_awaits_cook(const ProvenanceIndex &index, const char *osRoot,
                        const char *relativePath) noexcept {
  if ((osRoot == nullptr) || (relativePath == nullptr)) {
    return false;
  }
  const UnlistedFile file{index, osRoot, relativePath, {}};
  const std::vector<std::string> stems = stems_of(file.relative);
  return std::any_of(stems.begin(), stems.end(),
                     [&file](const std::string &stem) {
                       return !finished_cooks(file, stem).has_value();
                     });
}

} // namespace engine::content

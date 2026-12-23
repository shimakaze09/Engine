// Implements the editor's cached content-browser asset index: cold
// filesystem walk, suffix classification, and change-driven filter
// caching.

#include "editor_asset_index.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/content_signature.h"
#include "engine/content/content_walk.h"
#include "engine/content/cook_contract.h"
#include "engine/content/source_contents.h"
#include "engine/core/logging.h"
#include "engine/core/string_util.h"
#include "engine/core/vfs.h"
#include "engine/engine.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.asset_index";

std::vector<AssetIndexEntry> g_index{};
// Every entry's parts, grouped by parent in index order; an entry's run
// is [firstPart, firstPart + partCount).
std::vector<std::size_t> g_parts{};
// Every folder the walk entered, as its OS path in the generic '/'
// spelling AssetIndexEntry::folder and the root use, so a folder opened
// from its row filters by the string its assets carry on every platform;
// kept whether or not it holds an asset yet.
std::vector<std::string> g_folders{};
// What asset_index_folders lists: those folders and the root by their
// project paths.
std::vector<std::string> g_folderPaths{};
// Moves on with every change to the index: its upper half counts the walks,
// its lower half the changes since the last one.
std::uint64_t g_generation = 0ULL;
constexpr unsigned kWalkShift = 32U;
bool g_built = false;
// OS path the index was built from; "" folder in AssetFilterState/
// asset_index_child_folders means this root, since entry.folder stores the
// real root path (not an empty sentinel) for top-level files.
std::string g_rootOsPath{};

/// Moves the generation on for an index that is made anew.
void begin_walk() noexcept {
  g_generation = (asset_index_walk() + 1U) << kWalkShift;
}

/// Resolves the "" == index root sentinel to the real root OS path.
const char *resolve_folder(const char *requested) noexcept {
  return ((requested == nullptr) || (requested[0] == '\0'))
             ? g_rootOsPath.c_str()
             : requested;
}

/// True when `path` (case-sensitive) ends with `suffix`.
bool has_suffix(const char *path, const char *suffix) noexcept {
  const std::size_t pathLen = std::strlen(path);
  const std::size_t suffixLen = std::strlen(suffix);
  if (suffixLen > pathLen) {
    return false;
  }
  return std::strcmp(path + (pathLen - suffixLen), suffix) == 0;
}

/// Lowercases an ASCII extension in place for case-insensitive comparison.
void lower_ascii(char *text) noexcept {
  for (char *c = text; *c != '\0'; ++c) {
    *c = core::ascii_lower(*c);
  }
}

/// Copies `text` into a fixed field; false (field cleared) when it does
/// not fit whole.
bool copy_whole(char *out, std::size_t capacity,
                const std::string &text) noexcept {
  if (text.size() >= capacity) {
    out[0] = '\0';
    return false;
  }
  std::memcpy(out, text.c_str(), text.size() + 1U);
  return true;
}

/// `path` as a path from `root`; empty when it lies outside it.
std::filesystem::path path_below(const std::filesystem::path &path,
                                 const std::filesystem::path &root) noexcept {
  std::error_code ec{};
  const std::filesystem::path relative =
      std::filesystem::relative(path, root, ec);
  const bool inside = !ec && !relative.empty() && (*relative.begin() != "..");
  return inside ? relative : std::filesystem::path();
}

/// Writes the VFS path "<mount>/<relative>" of what lies at `relative`, a
/// '/'-separated path from the asset root; the mount alone for "." or "".
/// False, with `out` empty, when it does not fit whole.
bool mounted_path(const std::string &relative, char *out,
                  std::size_t capacity) noexcept {
  const bool isRoot = relative.empty() || (relative == ".");
  const int written =
      std::snprintf(out, capacity, "%s%s%s", active_config().assetMount,
                    isRoot ? "" : "/", isRoot ? "" : relative.c_str());
  if ((written < 0) || (static_cast<std::size_t>(written) >= capacity)) {
    out[0] = '\0';
    return false;
  }
  return true;
}

/// Fills `out` for a file the walk met: its paths, kind, thumbnail and
/// labels. False, with a logged warning, when a path field does not fit
/// whole.
bool index_file(const content::WalkedPath &file,
                AssetIndexEntry *out) noexcept {
  const std::filesystem::path &path = file.entry.path();
  // Every path field is an identity the browser resolves through (open,
  // spawn, metadata, thumbnail), so an entry that does not fit whole is
  // skipped with a diagnostic rather than indexed under a truncated
  // name that resolves to a different file.
  const std::string osPathStr = path.string();
  const std::string folderStr = path.parent_path().generic_string();
  const std::string nameStr = path.filename().string();
  if (!copy_whole(out->osPath, sizeof(out->osPath), osPathStr) ||
      !copy_whole(out->folder, sizeof(out->folder), folderStr) ||
      !copy_whole(out->name, sizeof(out->name), nameStr) ||
      !mounted_path(file.relative, out->virtualPath,
                    sizeof(out->virtualPath))) {
    char message[256] = {};
    std::snprintf(message, sizeof(message),
                  "asset skipped: path does not fit the index (%zu bytes, "
                  "name %zu bytes): ...%s",
                  osPathStr.size(), nameStr.size(),
                  osPathStr.c_str() +
                      ((osPathStr.size() > 120U) ? (osPathStr.size() - 120U)
                                                 : 0U));
    core::log_message(core::LogLevel::Warning, "editor", message);
    return false;
  }
  out->kind = classify_asset_kind(out->osPath, &out->isSource);
  out->pictureState = asset_picture_state(out->osPath);

  // The labels live in the entry's own sidecar; an entry without a
  // readable one (a cooked output, an unimported file) carries none.
  content::AssetSidecar sidecar{};
  out->hasSidecar =
      content::read_asset_sidecar(out->osPath, &sidecar) ==
      content::SidecarReadResult::Ok;
  if (out->hasSidecar) {
    out->labels = sidecar.labels;
    out->guid = sidecar.guid;
  }
  return true;
}

/// A GUID as an ordered key.
std::pair<std::uint64_t, std::uint64_t> guid_key(const core::AssetGuid &guid) {
  return {guid.high, guid.low};
}

/// Of `sources`, which share the identity `output` was cooked under, the one
/// it is a part of: the one in its folder, since each copy of a folder holds
/// its own, else the first.
std::size_t source_of(const AssetIndexEntry &output,
                      const std::vector<std::size_t> &sources) {
  for (const std::size_t source : sources) {
    if (std::strcmp(g_index[source].folder, output.folder) == 0) {
      return source;
    }
  }
  return sources.front();
}

/// Notes that the entry at `output` is what the source at `source` is cooked
/// to, and whether it was renamed since. The first counts when a source with
/// none beside it has several elsewhere.
void link_primary_output(std::size_t source, std::size_t output, bool renamed) {
  AssetIndexEntry &entry = g_index[source];
  entry.cookRenamed |= renamed;
  if (entry.primaryOutput == kNoAssetEntry) {
    entry.primaryOutput = output;
  }
}

/// Makes each output a source's cook recorded a part of that source, and
/// returns which source read each file its cook recorded, by path key.
std::map<std::uint64_t, std::size_t>
link_cooked_outputs(const content::ProvenanceIndex &provenance) {
  // Several share a GUID when one was copied together with its sidecar.
  std::map<std::pair<std::uint64_t, std::uint64_t>, std::vector<std::size_t>>
      sources;
  for (std::size_t i = 0U; i < g_index.size(); ++i) {
    if (core::asset_guid_is_valid(g_index[i].guid)) {
      sources[guid_key(g_index[i].guid)].push_back(i);
    }
  }
  std::map<std::uint64_t, std::size_t> readBy;
  const std::size_t mountLength = std::strlen(active_config().assetMount) + 1U;
  for (std::size_t i = 0U; i < g_index.size(); ++i) {
    const char *virtualPath = g_index[i].virtualPath;
    if (std::strlen(virtualPath) <= mountLength) {
      continue;
    }
    const content::ProvenanceIndex::Entry *record =
        content::find_provenance_entry(provenance, virtualPath + mountLength);
    const auto sharing = (record != nullptr)
                             ? sources.find(guid_key(record->ref.guid))
                             : sources.end();
    if (sharing == sources.end()) {
      continue;
    }
    const std::size_t source = source_of(g_index[i], sharing->second);
    if (source == i) {
      continue;
    }
    g_index[i].parent = source;
    if (record->ref.localId ==
        content::primary_output_local_id(g_index[source].kind)) {
      link_primary_output(source, i, record->renamed);
    }
    for (std::uint32_t d = 0U; d < record->dependencyCount; ++d) {
      readBy.emplace(
          content::make_path_key(
              provenance.dependencies[record->firstDependency + d].c_str())
              .value,
          source);
    }
  }
  return readBy;
}

/// Makes a file a source's cook read, with no sidecar of its own, a part
/// of that source. One with a sidecar (a texture the model uses) is an
/// asset in its own right and stays one.
void link_read_files(const std::map<std::uint64_t, std::size_t> &readBy) {
  for (std::size_t i = 0U; i < g_index.size(); ++i) {
    AssetIndexEntry &entry = g_index[i];
    if ((entry.parent != kNoAssetEntry) || entry.hasSidecar ||
        (entry.virtualPath[0] == '\0')) {
      continue;
    }
    const auto source =
        readBy.find(content::make_path_key(entry.virtualPath).value);
    if ((source != readBy.end()) && (source->second != i)) {
      entry.parent = source->second;
    }
  }
}

/// Groups every entry's parts into g_parts, and gives a source with no
/// thumbnail of its own its first part's that has one.
void group_parts() {
  g_parts.clear();
  for (const AssetIndexEntry &entry : g_index) {
    if (entry.parent != kNoAssetEntry) {
      ++g_index[entry.parent].partCount;
    }
  }
  std::size_t next = 0U;
  for (AssetIndexEntry &entry : g_index) {
    entry.firstPart = next;
    next += entry.partCount;
    entry.partCount = 0U;
  }
  g_parts.resize(next);
  for (std::size_t i = 0U; i < g_index.size(); ++i) {
    const std::size_t parent = g_index[i].parent;
    if (parent == kNoAssetEntry) {
      continue;
    }
    AssetIndexEntry &source = g_index[parent];
    g_parts[source.firstPart + source.partCount] = i;
    ++source.partCount;
    if ((source.pictureState == 0U) &&
        (source.thumbnailPart == kNoAssetEntry) &&
        (g_index[i].pictureState != 0U)) {
      source.thumbnailPart = i;
    }
  }
}

/// Folds what each source's cook made, and the files it read, under the
/// source. Cold: once per rebuild.
void link_parts(const std::filesystem::path &root) {
  content::ProvenanceIndex provenance{};
  // What it cannot read is not listed either.
  static_cast<void>(content::build_provenance_index(
      root.string().c_str(), active_config().assetMount, &provenance));
  link_read_files(link_cooked_outputs(provenance));
  group_parts();
}

/// Lists what the walk met: a folder in g_folders and its project path, a
/// file the browser shows in g_index. Returns whether to look into a folder:
/// one the catalog hides (the thumbnail cache, a '~' folder) is not content,
/// so the browser neither lists nor enters it.
bool list_walked(const content::WalkedPath &met) noexcept {
  if (met.folder) {
    if (content::is_hidden_content_path(met.relative.c_str())) {
      return false;
    }
    g_folders.push_back(met.entry.path().generic_string());
    char project[kMaxAssetIndexPath] = {};
    if (mounted_path(met.relative, project, sizeof(project))) {
      g_folderPaths.emplace_back(project);
    }
    return true;
  }
  const std::string name = met.entry.path().filename().string();
  AssetIndexEntry indexed{};
  if (!is_hidden_from_index(name.c_str()) && index_file(met, &indexed)) {
    g_index.push_back(indexed);
  }
  return true;
}

/// Case-insensitive substring search (ASCII).
bool contains_ci(const char *haystack, const char *needle) noexcept {
  if (needle[0] == '\0') {
    return true;
  }
  std::string h(haystack);
  std::string n(needle);
  lower_ascii(h.data());
  lower_ascii(n.data());
  return h.find(n) != std::string::npos;
}

/// Most "l:<label>" terms one query can hold.
constexpr std::size_t kMaxLabelTerms = 8U;

/// The query split into its "l:<label>" terms, as Unity's Project search
/// reads them, and the rest of its words joined by single spaces.
struct ParsedQuery final {
  char labels[kMaxLabelTerms][content::AssetMetadata::kMaxTagLength] = {};
  std::size_t labelCount = 0U;
  /// A label term that cannot be a label (too long, too many terms):
  /// nothing carries it, so nothing matches.
  bool impossible = false;
  char rest[sizeof(AssetFilterState::query)] = {};
};

ParsedQuery parse_query(const char *query) noexcept {
  ParsedQuery parsed{};
  std::size_t restLength = 0U;
  const char *cursor = query;
  while (*cursor != '\0') {
    while (*cursor == ' ') {
      ++cursor;
    }
    const char *word = cursor;
    while ((*cursor != '\0') && (*cursor != ' ')) {
      ++cursor;
    }
    const std::size_t length = static_cast<std::size_t>(cursor - word);
    if (length == 0U) {
      continue;
    }
    if ((length >= 2U) && ((word[0] == 'l') || (word[0] == 'L')) &&
        (word[1] == ':')) {
      const std::size_t labelLength = length - 2U;
      if (labelLength == 0U) {
        continue; // "l:" alone is a term still being typed
      }
      if ((labelLength >= content::AssetMetadata::kMaxTagLength) ||
          (parsed.labelCount == kMaxLabelTerms)) {
        parsed.impossible = true;
        continue;
      }
      std::memcpy(parsed.labels[parsed.labelCount], word + 2, labelLength);
      ++parsed.labelCount;
      continue;
    }
    if (restLength + length + 2U > sizeof(parsed.rest)) {
      continue;
    }
    if (restLength > 0U) {
      parsed.rest[restLength++] = ' ';
    }
    std::memcpy(parsed.rest + restLength, word, length);
    restLength += length;
  }
  return parsed;
}

/// `c` as is_listed_before compares it: a letter without its case, and a
/// separator before anything a name can hold, or "props-old" would part
/// "props" from what is in it.
constexpr unsigned char listing_key(char c) noexcept {
  return static_cast<unsigned char>((c == '/') ? '\1' : core::ascii_lower(c));
}

/// Whether what lies at `a` is listed before what lies at `b`, both paths with
/// '/' between their names: by name, a folder before what is in it. A file
/// system lists a folder in an order of its own, or in none.
bool is_listed_before(const char *a, const char *b) noexcept {
  std::size_t i = 0U;
  while ((a[i] != '\0') && (listing_key(a[i]) == listing_key(b[i]))) {
    ++i;
  }
  const unsigned char keyA = listing_key(a[i]);
  const unsigned char keyB = listing_key(b[i]);
  // Two names may differ in letter case alone.
  return (keyA != keyB) ? (keyA < keyB) : (std::strcmp(a, b) < 0);
}

/// Sorts `paths` as is_listed_before says.
void sort_listed(std::vector<std::string> *paths) noexcept {
  std::sort(paths->begin(), paths->end(),
            [](const std::string &a, const std::string &b) {
              return is_listed_before(a.c_str(), b.c_str());
            });
}

} // namespace

bool AssetFilterState::operator==(const AssetFilterState &other) const noexcept {
  return (std::strcmp(query, other.query) == 0) &&
         (typeMask == other.typeMask) &&
         (std::strcmp(folder, other.folder) == 0);
}

content::AssetTypeTag classify_asset_kind(const char *osPath,
                                          bool *outIsSource) noexcept {
  const content::AssetClassification bySuffix =
      content::classify_asset_path(osPath);
  if (outIsSource != nullptr) {
    *outIsSource = bySuffix.source;
  }
  return bySuffix.tag;
}

bool is_hidden_from_index(const char *filename) noexcept {
  return content::is_hidden_content_path(filename) ||
         content::is_asset_sidecar_path(filename) ||
         has_suffix(filename, ".cookmeta") || has_suffix(filename, ".hull") ||
         has_suffix(filename, content::kCookStampSuffix) ||
         has_suffix(filename, content::kCookJournalSuffix) ||
         has_suffix(filename, ".checksum") ||
         (std::strcmp(filename, content::kGeneratedManifestName) == 0);
}

bool rebuild_asset_index() noexcept {
  g_index.clear();
  g_parts.clear();
  g_folders.clear();
  g_folderPaths.clear();
  g_built = true;
  begin_walk();

  const std::filesystem::path root(active_config().editorAssetRoot);
  g_rootOsPath = root.generic_string();
  std::error_code ec{};
  if (!std::filesystem::is_directory(root, ec) || ec) {
    core::log_message(core::LogLevel::Warning, kLogChannel,
                      "asset root not found; index is empty");
    return false;
  }

  g_folderPaths.emplace_back(active_config().assetMount);
  // The walk that catalogues the project names a folder that cannot be read.
  static_cast<void>(content::walk_content(root, &list_walked));
  std::sort(g_index.begin(), g_index.end(),
            [](const AssetIndexEntry &a, const AssetIndexEntry &b) {
              return is_listed_before(a.virtualPath, b.virtualPath);
            });
  link_parts(root);
  sort_listed(&g_folderPaths);

  return true;
}

bool asset_virtual_path(const char *osPath, char *out,
                        std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  if ((osPath == nullptr) || (osPath[0] == '\0')) {
    return false;
  }
  const std::filesystem::path relative =
      path_below(std::filesystem::path(osPath),
                 std::filesystem::path(active_config().editorAssetRoot));
  return !relative.empty() &&
         mounted_path(relative.generic_string(), out, capacity);
}

bool asset_listed_path(const char *path, char *out,
                       std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  if ((path == nullptr) || (path[0] == '\0')) {
    return false;
  }
  char resolved[kMaxAssetIndexPath] = {};
  const bool inProject =
      core::vfs_resolve_os_path(path, resolved, sizeof(resolved));
  // The walk joins each name it finds to the root it was given, and so
  // does this.
  std::filesystem::path listed(active_config().editorAssetRoot);
  const std::filesystem::path relative =
      path_below(std::filesystem::path(inProject ? resolved : path), listed);
  if (relative.empty()) {
    return false;
  }
  for (const std::filesystem::path &part : relative) {
    if (part != ".") {
      listed /= part;
    }
  }
  std::error_code ec{};
  const bool folder = std::filesystem::is_directory(listed, ec) && !ec;
  return copy_whole(out, capacity,
                    folder ? listed.generic_string() : listed.string());
}

bool agent_asset_os_path(const char *argument, char *out,
                         std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  // The containment a cook stamp's paths meet.
  if (!content::cook_stamp_path_is_contained(argument)) {
    return false;
  }
  const std::string_view path(argument);
  const std::string_view mount(active_config().assetMount);
  const bool inProject =
      path.starts_with(mount) &&
      ((path.size() == mount.size()) || (path[mount.size()] == '/') ||
       (path[mount.size()] == '\\'));
  return inProject ? core::vfs_resolve_os_path(argument, out, capacity)
                   : core::copy_string_strict(out, capacity, argument);
}

const char *asset_index_root_folder() noexcept { return g_rootOsPath.c_str(); }

std::span<const std::string> asset_index_folders() noexcept {
  return g_folderPaths;
}

std::size_t asset_index_count() noexcept { return g_index.size(); }

void asset_index_reset() noexcept {
  g_index.clear();
  g_index.shrink_to_fit();
  g_parts.clear();
  g_parts.shrink_to_fit();
  g_folders.clear();
  g_folders.shrink_to_fit();
  g_folderPaths.clear();
  g_folderPaths.shrink_to_fit();
  g_rootOsPath.clear();
  g_built = false;
  begin_walk();
}

const AssetIndexEntry *asset_index_entry(std::size_t index) noexcept {
  if (index >= g_index.size()) {
    return nullptr;
  }
  return &g_index[index];
}

const AssetIndexEntry *asset_index_find(const char *path) noexcept {
  char listed[kMaxAssetIndexPath] = {};
  return asset_listed_path(path, listed, sizeof(listed))
             ? asset_index_listed(listed)
             : nullptr;
}

const AssetIndexEntry *asset_index_listed(const char *osPath) noexcept {
  for (const AssetIndexEntry &entry : g_index) {
    if (std::strcmp(entry.osPath, osPath) == 0) {
      return &entry;
    }
  }
  return nullptr;
}

std::size_t asset_index_part(std::size_t parent, std::size_t part) noexcept {
  if ((parent >= g_index.size()) || (part >= g_index[parent].partCount)) {
    return kNoAssetEntry;
  }
  return g_parts[g_index[parent].firstPart + part];
}

std::uint64_t asset_index_generation() noexcept { return g_generation; }

std::uint64_t asset_index_walk() noexcept { return g_generation >> kWalkShift; }

bool asset_index_built() noexcept { return g_built; }

bool asset_entry_matches_filter(const AssetIndexEntry &entry,
                                const AssetFilterState &filter) noexcept {
  if ((filter.typeMask & asset_kind_bit(entry.kind)) == 0U) {
    return false;
  }
  if (filter.query[0] == '\0') {
    return std::strcmp(entry.folder, resolve_folder(filter.folder)) == 0;
  }
  const ParsedQuery parsed = parse_query(filter.query);
  if (parsed.impossible) {
    return false;
  }
  for (std::size_t i = 0U; i < parsed.labelCount; ++i) {
    if (!content::asset_labels_has(entry.labels, parsed.labels[i])) {
      return false;
    }
  }
  if (parsed.labelCount == 0U) {
    return contains_ci(entry.name, filter.query) ||
           contains_ci(entry.virtualPath, filter.query);
  }
  return (parsed.rest[0] == '\0') || contains_ci(entry.name, parsed.rest) ||
         contains_ci(entry.virtualPath, parsed.rest);
}

bool set_asset_index_labels(const char *osPath,
                            const content::AssetLabels &labels) noexcept {
  if (osPath == nullptr) {
    return false;
  }
  for (AssetIndexEntry &entry : g_index) {
    if (std::strcmp(entry.osPath, osPath) == 0) {
      entry.labels = labels;
      ++g_generation;
      return true;
    }
  }
  return false;
}

bool renew_asset_index_picture(const char *osPath) noexcept {
  for (AssetIndexEntry &entry : g_index) {
    if (std::strcmp(entry.osPath, osPath) == 0) {
      entry.pictureState = asset_picture_state(osPath);
      return true;
    }
  }
  return false;
}

std::string asset_picture_path(const char *osPath) {
  const std::filesystem::path path(osPath);
  return (path.parent_path() / ".thumbnails" /
          (path.filename().string() + ".png"))
      .string();
}

std::uint64_t asset_picture_state(const char *osPath) {
  const std::string picture = asset_picture_path(osPath);
  return core::os_file_exists(picture.c_str())
             ? content::file_signature(picture.c_str())
             : 0U;
}

bool refresh_asset_filter_cache(const AssetFilterState &filter,
                                AssetFilterCache *cache) noexcept {
  if (cache == nullptr) {
    return false;
  }
  if (cache->valid && (cache->appliedGeneration == g_generation) &&
      (cache->appliedFilter == filter)) {
    return false;
  }

  cache->matches.clear();
  cache->matches.reserve(g_index.size());
  for (std::size_t i = 0U; i < g_index.size(); ++i) {
    if (asset_entry_matches_filter(g_index[i], filter)) {
      cache->matches.push_back(i);
    }
  }
  cache->appliedGeneration = g_generation;
  cache->appliedFilter = filter;
  cache->valid = true;
  return true;
}

bool refresh_child_folder_cache(const char *folder,
                                AssetChildFolderCache *cache) noexcept {
  if (cache == nullptr) {
    return false;
  }
  const char *requested = (folder != nullptr) ? folder : "";
  if (cache->valid && (cache->appliedGeneration == g_generation) &&
      (std::strcmp(cache->appliedFolder, requested) == 0)) {
    return false;
  }

  const std::filesystem::path parent(resolve_folder(requested));
  cache->children.clear();
  for (const std::string &walked : g_folders) {
    if (std::filesystem::path(walked).parent_path() == parent) {
      cache->children.push_back(walked);
    }
  }

  sort_listed(&cache->children);
  cache->appliedGeneration = g_generation;
  std::snprintf(cache->appliedFolder, sizeof(cache->appliedFolder), "%s",
               requested);
  cache->valid = true;
  return true;
}

AssetOpenAction resolve_asset_open_action(content::AssetTypeTag kind,
                                          bool isSource) noexcept {
  const content::AssetTypeDescriptor &descriptor =
      content::asset_type_descriptor(kind);
  // Only the source of a cooked type (a .gltf beside its .mesh) stops at
  // selecting it, since the runtime loads the cooked file; a source-policy
  // file (a .scene, a .mat) is the asset itself and takes its action.
  if (isSource && (descriptor.policy == content::AssetSourcePolicy::Cooked)) {
    return AssetOpenAction::SelectOnly;
  }
  switch (descriptor.action) {
  case content::AssetPrimaryAction::Instantiate:
    return AssetOpenAction::PlaceAsset;
  case content::AssetPrimaryAction::OpenDocument:
    return AssetOpenAction::OpenScene;
  case content::AssetPrimaryAction::EditInPlace:
    return AssetOpenAction::EditInPlace;
  case content::AssetPrimaryAction::Select:
    break;
  }
  return AssetOpenAction::SelectOnly;
}

bool asset_opens(content::AssetTypeTag kind, bool isSource) noexcept {
  const AssetOpenAction action = resolve_asset_open_action(kind, isSource);
  return (action == AssetOpenAction::OpenScene) ||
         (action == AssetOpenAction::EditInPlace);
}

} // namespace engine::editor

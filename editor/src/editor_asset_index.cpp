// Implements the editor's cached content-browser asset index: cold
// filesystem walk, suffix classification, and change-driven filter
// caching.

#include "editor_asset_index.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/logging.h"
#include "engine/core/string_util.h"
#include "engine/engine.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.asset_index";

// Mirrors the old draw_asset_tree bound: keeps the walk loop-free even on
// filesystems with linked or absurdly deep directory layouts.
constexpr std::size_t kMaxAssetTreeDepth = 32U;

std::vector<AssetIndexEntry> g_index{};
// Every folder the walk entered, as its OS path in the generic '/'
// spelling AssetIndexEntry::folder and the root use, so a folder opened
// from its row filters by the string its assets carry on every platform;
// kept whether or not it holds an asset yet.
std::vector<std::string> g_folders{};
std::uint64_t g_generation = 0ULL;
bool g_built = false;
// OS path the index was built from; "" folder in AssetFilterState/
// asset_index_child_folders means this root, since entry.folder stores the
// real root path (not an empty sentinel) for top-level files.
std::string g_rootOsPath{};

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

/// True for the files the browser hides from authors: what the catalog
/// hides (a dot-file), and the import metadata and cook bookkeeping
/// beside the content, as Unity hides .meta files and Godot hides
/// .import files.
bool is_hidden_from_index(const std::filesystem::path &path) noexcept {
  const std::string filename = path.filename().string();
  return content::is_hidden_content_path(filename.c_str()) ||
         content::is_asset_sidecar_path(filename.c_str()) ||
         has_suffix(filename.c_str(), ".cookmeta") ||
         has_suffix(filename.c_str(), ".cookstamp") ||
         has_suffix(filename.c_str(), ".checksum") ||
         (filename == "generated.manifest");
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

/// Builds the VFS virtual path ("<mount>/<relative>") for an indexed entry;
/// leaves outPath empty when the entry falls outside the configured root.
/// False only when the path does not fit the field whole.
bool make_virtual_path(const std::filesystem::path &entryPath,
                       const std::filesystem::path &root, char *outPath,
                       std::size_t capacity) noexcept {
  outPath[0] = '\0';
  std::error_code ec{};
  const std::filesystem::path relative =
      std::filesystem::relative(entryPath, root, ec);
  if (ec || relative.empty() || (*relative.begin() == "..")) {
    return true;
  }
  const std::string generic = relative.generic_string();
  const int written = std::snprintf(outPath, capacity, "%s/%s",
                                    active_config().assetMount,
                                    generic.c_str());
  if ((written < 0) || (static_cast<std::size_t>(written) >= capacity)) {
    outPath[0] = '\0';
    return false;
  }
  return true;
}

/// Fills `out` for the file at `path` under the browser's `root`: its
/// paths, kind, thumbnail and labels. False, with a logged warning, when a
/// path field does not fit whole.
bool index_file(const std::filesystem::path &path,
                const std::filesystem::path &root,
                AssetIndexEntry *out) noexcept {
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
      !make_virtual_path(path, root, out->virtualPath,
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

  std::error_code thumbEc{};
  const std::filesystem::path thumbPath =
      path.parent_path() / ".thumbnails" /
      (nameStr + ".png");
  out->hasThumbnail =
      std::filesystem::is_regular_file(thumbPath, thumbEc) && !thumbEc;

  // The labels live in the entry's own sidecar; an entry without a
  // readable one (a cooked output, an unimported file) carries none.
  content::AssetSidecar sidecar{};
  out->hasSidecar =
      content::read_asset_sidecar(out->osPath, &sidecar) ==
      content::SidecarReadResult::Ok;
  if (out->hasSidecar) {
    out->labels = sidecar.labels;
  }
  return true;
}

/// Recursively appends indexable files under `dir` into g_index.
void walk_directory(const std::filesystem::path &dir,
                    const std::filesystem::path &root,
                    std::size_t depth) noexcept {
  if (depth >= kMaxAssetTreeDepth) {
    return;
  }
  std::error_code ec{};
  for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
    if (ec) {
      break;
    }
    std::error_code symlinkEc{};
    const bool isSymlink = entry.is_symlink(symlinkEc) && !symlinkEc;
    if (isSymlink) {
      continue;
    }
    std::error_code kindEc{};
    if (entry.is_directory(kindEc) && !kindEc) {
      // A folder the catalog hides (the thumbnail cache, a '~' folder) is
      // not content, so the browser neither lists nor enters it; its
      // parents were checked on the way down.
      if (!content::is_hidden_content_path(
              entry.path().filename().generic_string().c_str())) {
        g_folders.push_back(entry.path().generic_string());
        walk_directory(entry.path(), root, depth + 1U);
      }
      continue;
    }
    if (!entry.is_regular_file(kindEc) || kindEc) {
      continue;
    }
    if (is_hidden_from_index(entry.path())) {
      continue;
    }

    AssetIndexEntry indexed{};
    if (index_file(entry.path(), root, &indexed)) {
      g_index.push_back(indexed);
    }
  }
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

bool rebuild_asset_index() noexcept {
  g_index.clear();
  g_folders.clear();
  g_built = true;
  ++g_generation;

  const std::filesystem::path root(active_config().editorAssetRoot);
  g_rootOsPath = root.generic_string();
  std::error_code ec{};
  if (!std::filesystem::is_directory(root, ec) || ec) {
    core::log_message(core::LogLevel::Warning, kLogChannel,
                      "asset root not found; index is empty");
    return false;
  }

  walk_directory(root, root, 0U);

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
  return make_virtual_path(
             std::filesystem::path(osPath),
             std::filesystem::path(active_config().editorAssetRoot), out,
             capacity) &&
         (out[0] != '\0');
}

const char *asset_index_root_folder() noexcept { return g_rootOsPath.c_str(); }

std::size_t asset_index_count() noexcept { return g_index.size(); }

void asset_index_reset() noexcept {
  g_index.clear();
  g_index.shrink_to_fit();
  g_folders.clear();
  g_folders.shrink_to_fit();
  g_rootOsPath.clear();
  g_built = false;
  ++g_generation;
}

const AssetIndexEntry *asset_index_entry(std::size_t index) noexcept {
  if (index >= g_index.size()) {
    return nullptr;
  }
  return &g_index[index];
}

std::uint64_t asset_index_generation() noexcept { return g_generation; }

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

  std::sort(cache->children.begin(), cache->children.end());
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

} // namespace engine::editor

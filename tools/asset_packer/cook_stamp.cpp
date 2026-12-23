// Implements the packer's incremental cook bookkeeping: content and
// import-settings hashing, dependency digests, cook stamps and their
// relocation for a move, and the should-repack decision. What a cook no
// longer makes is stale_outputs.cpp's.

#include "packer_shared.h"

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_metadata.h"
#include "engine/content/asset_provenance.h"
#include "engine/content/asset_staleness.h"
#include "engine/content/cook_contract.h"
#include "engine/content/cook_stamp_names.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "engine/content/asset_type_table.h"
#include "engine/core/atomic_file.h"
#include "engine/core/hash.h"
#include "engine/core/json.h"
#include "engine/core/string_util.h"

bool file_exists(const char *path) {
  if (path == nullptr) {
    return false;
  }

  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  if (file == nullptr) {
    return false;
  }

  std::fclose(file);
  return true;
}

/// Writes a complete text buffer through a staged atomic replacement so
/// interrupted cooks cannot leave truncated outputs.
bool write_text_file(const char *path, const char *text, std::size_t textSize) {
  if ((path == nullptr) || (text == nullptr)) {
    return false;
  }
  return engine::core::atomic_write_file(path, text, textSize);
}

std::uint64_t hash_file_contents(const char *path, bool *ok) {
  if (ok != nullptr) {
    *ok = false;
  }

  if (path == nullptr) {
    return 0ULL;
  }
  // Only regular files are fingerprinted: a device or FIFO named by a
  // stamp or sidecar would otherwise be read until it ends, which a
  // device never does.
  std::error_code statusError{};
  if (!std::filesystem::is_regular_file(std::filesystem::path(path),
                                        statusError) ||
      statusError) {
    return 0ULL;
  }

  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  if (file == nullptr) {
    return 0ULL;
  }

  std::uint64_t hash = engine::core::kFnv1a64Offset;
  unsigned char buffer[4096] = {};
  while (true) {
    const std::size_t bytesRead = std::fread(buffer, 1U, sizeof(buffer), file);
    if (bytesRead == 0U) {
      break;
    }
    for (std::size_t i = 0U; i < bytesRead; ++i) {
      hash = engine::core::fnv1a_64_append(hash, buffer[i]);
    }
  }

  const bool readFailed = std::ferror(file) != 0;
  const bool closeFailed = std::fclose(file) != 0;
  if (readFailed || closeFailed) {
    return 0ULL;
  }
  if (ok != nullptr) {
    *ok = true;
  }
  return hash;
}

namespace {

/// The directory the stamp of `outputPath` lives in ("." for a bare name).
std::filesystem::path stamp_directory(const char *outputPath) {
  const std::filesystem::path parent =
      std::filesystem::path(outputPath).parent_path();
  return parent.empty() ? std::filesystem::path(".") : parent;
}

/// Rewrites an invoked OS path relative to the stamp's directory, the
/// form a schema-4 stamp records; empty when it cannot be
/// expressed.
std::string stamp_relative_path(const char *outputPath,
                                const std::string &path) {
  std::error_code ec{};
  const std::filesystem::path base =
      std::filesystem::absolute(stamp_directory(outputPath), ec)
          .lexically_normal();
  if (ec) {
    return std::string{};
  }
  const std::filesystem::path target =
      std::filesystem::absolute(std::filesystem::path(path), ec)
          .lexically_normal();
  if (ec) {
    return std::string{};
  }
  return target.lexically_relative(base).generic_string();
}

/// Appends one stamp line, refusing anything the readers would not take
/// back whole.
bool append_stamp_line(std::string *stamp, const std::string &line) {
  if ((line.size() + 1U) > kMaxCookStampLineBytes) {
    std::fprintf(stderr,
                 "error: cook stamp line exceeds %zu bytes; the path is "
                 "too long to certify: %s\n",
                 kMaxCookStampLineBytes, line.c_str());
    return false;
  }
  *stamp += line;
  *stamp += '\n';
  return true;
}

/// The document among `outputs` at `path`, or null for another output.
const CookedDocument *find_document(const CookOutputs &outputs,
                                    const std::string &path) {
  for (const CookedDocument &document : outputs.documents) {
    if (document.path == path) {
      return &document;
    }
  }
  return nullptr;
}

/// Where the first ASCII character of `text` from `at` on is; its size when
/// there is none.
std::size_t next_ascii(const std::string &text, std::size_t at) noexcept {
  while ((at < text.size()) &&
         (static_cast<unsigned char>(text[at]) >= 0x80U)) {
    ++at;
  }
  return at;
}

/// Whether two names are equal once their letters are folded and every
/// character outside ASCII is left out: true for two that differ in letter
/// case alone, and for some that do not.
bool equal_in_ascii(const std::string &a, const std::string &b) noexcept {
  std::size_t i = next_ascii(a, 0U);
  std::size_t j = next_ascii(b, 0U);
  while ((i < a.size()) && (j < b.size()) &&
         (engine::core::ascii_lower(a[i]) == engine::core::ascii_lower(b[j]))) {
    i = next_ascii(a, i + 1U);
    j = next_ascii(b, j + 1U);
  }
  return (i == a.size()) && (j == b.size());
}

/// The hash the stamp records for the output at `path`: the one
/// `document` gives when it is one whose file is there, else of the
/// committed bytes, so a missing or unreadable output blocks the commit
/// marker instead of being certified.
bool output_hash(const CookedDocument *document, const std::string &path,
                 std::uint64_t *outHash) {
  bool ok = false;
  if (document != nullptr) {
    std::error_code ec{};
    ok = std::filesystem::is_regular_file(std::filesystem::path(path), ec);
    *outHash = document->hash;
  } else {
    *outHash = hash_file_contents(path.c_str(), &ok);
  }
  if (!ok) {
    std::fprintf(stderr,
                 "error: cooked output missing or not a regular file at "
                 "stamp time: %s\n",
                 path.c_str());
  }
  return ok;
}

/// The path a stamp records for `path`, an output or a blocked document;
/// empty, said on stderr, when it lies outside the stamp's directory.
std::string contained_stamp_path(const char *outputPath,
                                 const std::string &path) {
  std::string relative = stamp_relative_path(outputPath, path);
  if (!engine::content::cook_stamp_path_is_contained(relative.c_str())) {
    std::fprintf(stderr,
                 "error: cooked output lies outside the cook stamp's "
                 "directory and cannot be certified: %s\n",
                 path.c_str());
    relative.clear();
  }
  return relative;
}

} // namespace

std::string normalized_os_path(const std::string &path) {
  std::error_code ec{};
  const std::filesystem::path absolute =
      std::filesystem::absolute(std::filesystem::path(path), ec);
  if (ec) {
    return std::filesystem::path(path).lexically_normal().generic_string();
  }
  return absolute.lexically_normal().generic_string();
}

bool names_same_file(const std::string &a, const std::string &b) {
  if (a == b) {
    return true;
  }
  // Two hard links are one file too, and deleting one of them leaves the
  // other: names that differ in more than an ASCII letter's case are taken
  // for one only where the file has a single entry.
  const std::filesystem::path file(a);
  std::error_code ec{};
  return equal_in_ascii(a, b) &&
         std::filesystem::equivalent(file, std::filesystem::path(b), ec) &&
         (engine::core::equals_ignoring_case(a.c_str(), b.c_str()) ||
          (std::filesystem::hard_link_count(file, ec) == 1U));
}

std::string stamp_joined_path(const char *outputPath,
                              const std::string &recorded) {
  const std::filesystem::path base = stamp_directory(outputPath);
  if (base == std::filesystem::path(".")) {
    return std::filesystem::path(recorded).lexically_normal().string();
  }
  return (base / std::filesystem::path(recorded)).lexically_normal().string();
}

std::string cook_record_path(const char *outputPath, const std::string &path) {
  const std::string relative = stamp_relative_path(outputPath, path);
  return relative.empty() ? normalized_os_path(path) : relative;
}

bool append_record_line(std::string *record, const char *outputPath,
                        const char *key, const std::string &value,
                        const std::string &path) {
  const std::string relative = contained_stamp_path(outputPath, path);
  return !relative.empty() &&
         append_stamp_line(record,
                           std::string(key) + " " + value + " " + relative);
}

bool build_dependency_digests(const std::vector<std::string> &dependencyPaths,
                              std::vector<DependencyDigest> *outDigests) {
  if (outDigests == nullptr) {
    return false;
  }

  outDigests->clear();
  outDigests->reserve(dependencyPaths.size());
  for (const std::string &path : dependencyPaths) {
    bool ok = false;
    const std::uint64_t hash = hash_file_contents(path.c_str(), &ok);
    if (!ok) {
      std::fprintf(stderr, "error: dependency missing or unreadable: %s\n",
                   path.c_str());
      return false;
    }
    DependencyDigest digest{};
    digest.path = path;
    digest.hash = hash;
    outDigests->push_back(digest);
  }

  return true;
}

bool cooked_output_local_id(const std::string &stem,
                            const std::string &outputPath,
                            std::uint64_t *outLocalId) {
  if (outLocalId == nullptr) {
    return false;
  }
  const std::string name =
      std::filesystem::path(outputPath).filename().string();
  const std::string subName(engine::content::cooked_sub_name(stem, name));
  if (subName.empty()) {
    return false;
  }
  *outLocalId = engine::content::asset_local_id(subName.c_str());
  return true;
}

std::uint64_t hash_import_settings(const ImportSettings &settings) {
  std::uint64_t hash = engine::core::kFnv1a64Offset;
  auto feed = [&](const void *data, std::size_t size) {
    const auto *bytes = static_cast<const unsigned char *>(data);
    for (std::size_t i = 0U; i < size; ++i) {
      hash = engine::core::fnv1a_64_append(hash, bytes[i]);
    }
  };
  feed(&settings.meshIndex, sizeof(settings.meshIndex));
  feed(&settings.primitiveIndex, sizeof(settings.primitiveIndex));
  feed(&settings.scaleFactor, sizeof(settings.scaleFactor));
  feed(&settings.upAxis, sizeof(settings.upAxis));
  feed(&settings.generateNormals, sizeof(settings.generateNormals));
  // Fed only when on, so the key of every cook with it off, as every cook
  // was before the setting, and the stamp certifying it, stays what it
  // was; a cook taking today's default recooks once. With it comes the
  // revision of what that cook writes beside the meshes (the model
  // prefab), so a change there recooks only the cooks that write it.
  if (settings.importAllPrimitives) {
    feed(&settings.importAllPrimitives, sizeof(settings.importAllPrimitives));
    feed(kAllPrimitivesOutputRevision, sizeof(kAllPrimitivesOutputRevision));
  }
  if (settings.primitivesAsSections) {
    feed(&settings.primitivesAsSections, sizeof(settings.primitivesAsSections));
    feed(kSectionsOutputRevision, sizeof(kSectionsOutputRevision));
  }
  return hash;
}

std::uint64_t cook_settings_key(std::uint64_t importSettingsHash,
                                const char *logicRevision) {
  std::uint64_t hash = importSettingsHash;
  if (logicRevision == nullptr) {
    return hash;
  }
  // The terminator is fed too, so "a" + "b" and "ab" cannot collide.
  const std::size_t length = std::strlen(logicRevision) + 1U;
  for (std::size_t i = 0U; i < length; ++i) {
    hash = engine::core::fnv1a_64_append(
        hash, static_cast<unsigned char>(logicRevision[i]));
  }
  return hash;
}

void sort_dependency_digests(std::vector<DependencyDigest> &digests) {
  std::sort(digests.begin(), digests.end(),
            [](const DependencyDigest &a, const DependencyDigest &b) {
              return a.path < b.path;
            });
}

bool make_cookstamp_path(const char *outputPath, char *outPath,
                         std::size_t outPathSize) {
  if ((outputPath == nullptr) || (outPath == nullptr) || (outPathSize == 0U)) {
    return false;
  }
  const int written =
      std::snprintf(outPath, outPathSize, "%s%s", outputPath,
                    engine::content::kCookStampSuffix);
  return (written > 0) && (written < static_cast<int>(outPathSize));
}

bool is_valid_platform_tag(const char *platformTag) {
  if ((platformTag == nullptr) || (platformTag[0] == '\0')) {
    return false;
  }
  for (const char *c = platformTag; *c != '\0'; ++c) {
    if ((*c == ' ') || (*c == '\t') || (*c == '\n') || (*c == '\r')) {
      return false;
    }
  }
  return std::strlen(platformTag) < 64U;
}

bool write_cook_stamp(const char *outputPath, const CookSource *source,
                      std::uint64_t sourceHash,
                      const std::vector<DependencyDigest> &dependencies,
                      std::uint64_t importSettingsHash, const char *platformTag,
                      const CookOutputs &outputs) {
  char stampPath[512] = {};
  if (!make_cookstamp_path(outputPath, stampPath, sizeof(stampPath))) {
    return false;
  }
  if (!is_valid_platform_tag(platformTag)) {
    std::fprintf(stderr, "error: invalid cook platform tag\n");
    return false;
  }

  // The stamp is the cook's commit marker (written after every output),
  // so it must itself land atomically or not at all.
  // Schema 4 records every path relative to the stamp's own directory,
  // so the stamp certifies the same files from any working directory,
  // and an output must live inside that directory.
  std::string stamp{};
  char line[128] = {};
  std::snprintf(line, sizeof(line), "SCHEMA %u\nTOOL_VERSION %u\n",
                static_cast<unsigned int>(kCookStampSchema),
                static_cast<unsigned int>(kCookToolVersion));
  stamp += line;
  std::snprintf(line, sizeof(line), "SOURCE_HASH %016llx\n",
                static_cast<unsigned long long>(sourceHash));
  stamp += line;
  std::snprintf(line, sizeof(line), "IMPORT_HASH %016llx\n",
                static_cast<unsigned long long>(importSettingsHash));
  stamp += line;
  std::snprintf(line, sizeof(line), "PLATFORM %s\n", platformTag);
  stamp += line;

  // The producing source's identity, so the catalog reads a cooked
  // output's provenance instead of inferring it from the filename.
  // A source with no sidecar has no identity to record; the cook still
  // runs, and the catalog reports the output as unidentified.
  const bool haveSourceGuid =
      (source != nullptr) && engine::core::asset_guid_is_valid(source->guid);
  if (haveSourceGuid) {
    char guidText[engine::content::kAssetGuidTextLength + 1U] = {};
    if (!engine::content::format_asset_guid(source->guid, guidText,
                                            sizeof(guidText))) {
      return false;
    }
    if (!append_stamp_line(&stamp, std::string("SOURCE_GUID ") + guidText)) {
      return false;
    }
  }
  const std::string stem =
      haveSourceGuid ? cooked_outputs_stem(*source, outputPath) : "";
  for (const DependencyDigest &dependency : dependencies) {
    // A dependency on another volume has no path relative to the stamp:
    // Windows drives share no root, so a project on one drive cooking
    // against sources or an SDK on another could not write a stamp at
    // all. Such a dependency is recorded by its normalized absolute path.
    // That keeps what a dependency line has to guarantee — it names the
    // same file from any working directory — and needs no containment,
    // because a dependency is only ever read and hashed, never removed.
    // The reader's join already yields an absolute operand unchanged.
    // Outputs stay strict below: they are what retirement deletes.
    const std::string relative = cook_record_path(outputPath, dependency.path);
    if (relative.empty()) {
      std::fprintf(stderr,
                   "error: dependency path cannot be recorded relative to "
                   "the cook stamp: %s\n",
                   dependency.path.c_str());
      return false;
    }
    if (!append_stamp_line(&stamp,
                           std::string("DEP_HASH ") +
                               engine::core::hex_u64(dependency.hash).text +
                               " " + relative)) {
      return false;
    }
  }
  for (const std::string &producedPath : outputs.paths) {
    const std::string relative = contained_stamp_path(outputPath, producedPath);
    const CookedDocument *document = find_document(outputs, producedPath);
    std::uint64_t producedHash = 0ULL;
    if (relative.empty() ||
        !output_hash(document, producedPath, &producedHash) ||
        !append_record_line(&stamp, outputPath, "OUTPUT",
                            engine::core::hex_u64(producedHash).text,
                            producedPath)) {
      return false;
    }

    // An output that is a runtime asset form -- a cooked mesh, a clip,
    // or a document such as the model prefab -- gets its local id
    // recorded beside it. Derived from the name here, at cook time, where
    // the source is known for certain; the catalog never re-derives it.
    // A path the catalog hides (the thumbnail cache, a '~' folder) is
    // never catalogued, so what lives there gets none.
    if (engine::content::is_hidden_content_path(relative.c_str()) ||
        !engine::content::asset_is_runtime_form(
            engine::content::classify_asset_path(relative.c_str()))) {
      continue;
    }
    std::uint64_t localId = 0ULL;
    if (!cooked_output_local_id(stem, relative, &localId)) {
      continue;
    }
    if (!append_record_line(&stamp, outputPath, "ASSET",
                            engine::core::hex_u64(localId).text,
                            producedPath)) {
      return false;
    }
  }
  for (const BlockedDocument &document : outputs.blocked) {
    char guidText[engine::content::kAssetGuidTextLength + 1U] = {};
    if (!engine::content::format_asset_guid(document.guid, guidText,
                                            sizeof(guidText)) ||
        !append_record_line(&stamp, outputPath, "BLOCKED", guidText,
                            document.path)) {
      return false;
    }
  }

  return engine::core::atomic_write_file(stampPath, stamp.data(),
                                         stamp.size());
}

bool relocate_cook_stamp(
    const char *outputPath, const char *toOutputPath,
    const std::function<std::string(const std::string &)> &relocate,
    std::string *outText) {
  char stampPath[512] = {};
  if ((outText == nullptr) ||
      !make_cookstamp_path(outputPath, stampPath, sizeof(stampPath))) {
    return false;
  }
  std::ifstream in(std::filesystem::path(stampPath), std::ios::binary);
  if (!in) {
    return false;
  }
  // A dependency line is "DEP_HASH <16 hex digits> <path>", as
  // write_cook_stamp records it; outputs stay inside the stamp's folder
  // and move with it, so every other line holds as it is.
  const std::string key = "DEP_HASH ";
  constexpr std::size_t kHashDigits = 16U;
  const std::size_t pathAt = key.size() + kHashDigits + 1U;
  outText->clear();
  std::string line{};
  while (std::getline(in, line)) {
    // A checkout may have given the stamp CR LF line ends.
    if (!line.empty() && (line.back() == '\r')) {
      line.pop_back();
    }
    if ((line.compare(0U, key.size(), key) != 0) || (line.size() <= pathAt)) {
      *outText += line;
      *outText += '\n';
      continue;
    }
    const std::string moved =
        relocate(stamp_joined_path(outputPath, line.substr(pathAt)));
    const std::string recorded = cook_record_path(toOutputPath, moved);
    if (recorded.empty() ||
        !append_stamp_line(outText, line.substr(0U, pathAt) + recorded)) {
      return false;
    }
  }
  return in.eof();
}

namespace {

/// Adds to `outputs` the one the stamp of `outputPath` lists as `listed`, a
/// path relative to the stamp, unless an asset of its own has its place.
void add_listed_output(const char *outputPath,
                       const engine::content::StampedNames &names,
                       const char *listed, std::uint64_t hash,
                       std::vector<OutputRecord> *outputs) {
  const std::string found = names.find(listed);
  if (found.empty()) {
    return;
  }
  OutputRecord record{};
  record.path = stamp_joined_path(outputPath, found);
  if (names.renamed() && (found == listed)) {
    record.renamedPath = stamp_joined_path(outputPath, names.now(listed));
  }
  record.hash = hash;
  record.document = engine::content::cook_output_is_document(listed);
  outputs->push_back(std::move(record));
}

} // namespace

bool read_cook_stamp(const char *outputPath, std::uint64_t *outSourceHash,
                     std::vector<DependencyDigest> *outDependencies,
                     std::uint64_t *outImportSettingsHash,
                     std::uint32_t *outToolVersion,
                     std::vector<OutputRecord> *outOutputs,
                     std::string *outPlatformTag, std::uint32_t *outSchema) {
  if ((outSourceHash == nullptr) || (outDependencies == nullptr)) {
    return false;
  }

  char stampPath[512] = {};
  if (!make_cookstamp_path(outputPath, stampPath, sizeof(stampPath))) {
    return false;
  }

  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, stampPath, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(stampPath, "rb");
#endif
  if (file == nullptr) {
    return false;
  }

  *outSourceHash = 0ULL;
  outDependencies->clear();
  if (outImportSettingsHash != nullptr) {
    *outImportSettingsHash = 0ULL;
  }
  if (outToolVersion != nullptr) {
    *outToolVersion = 0U;
  }
  if (outOutputs != nullptr) {
    outOutputs->clear();
  }
  if (outPlatformTag != nullptr) {
    outPlatformTag->clear();
  }

  // Schema 4 paths are stamp-relative and OUTPUT paths contained; a
  // legacy stamp's paths are its invocation paths, kept verbatim only so
  // the tool-version gate can recook it — they are never retired.
  const engine::content::StampedNames names =
      engine::content::read_stamped_names(outputPath);
  std::uint32_t schema = 0U;
  if (outSchema != nullptr) {
    *outSchema = 0U;
  }
  // A path stops at a CR as at the LF: the terminator a checkout may have
  // given the stamp's lines.
  char line[kMaxCookStampLineBytes] = {};
  while (std::fgets(line, static_cast<int>(sizeof(line)), file) != nullptr) {
    const std::size_t lineLength = std::strlen(line);
    if ((lineLength > 0U) && (line[lineLength - 1U] != '\n') &&
        (std::feof(file) == 0)) {
      // Longer than the writer emits: a truncated path would name a
      // different file, so the stamp is corrupt and recooks.
      std::fclose(file);
      return false;
    }
    unsigned long long hash = 0ULL;
    unsigned int toolVersion = 0U;
    unsigned int declaredSchema = 0U;
    if (std::sscanf(line, "SCHEMA %u", &declaredSchema) == 1) {
      // Any schema but this build's is unreadable rather than partially
      // trusted, and the caller recooks to get a stamp it can read back.
      // Newer is obvious: its lines have meanings this reader does not
      // know. Older matters just as much now that the stamp carries the
      // provenance the catalog resolves cooked outputs through — an
      // older stamp simply does not have it, and accepting one would
      // leave those outputs unidentified with nothing to say why.
      if (declaredSchema != kCookStampSchema) {
        std::fclose(file);
        return false;
      }
      schema = declaredSchema;
      if (outSchema != nullptr) {
        *outSchema = schema;
      }
      continue;
    }
    if (std::sscanf(line, "TOOL_VERSION %u", &toolVersion) == 1) {
      if (outToolVersion != nullptr) {
        *outToolVersion = static_cast<std::uint32_t>(toolVersion);
      }
      continue;
    }
    if (std::sscanf(line, "SOURCE_HASH %llx", &hash) == 1) {
      *outSourceHash = static_cast<std::uint64_t>(hash);
      continue;
    }

    if (std::sscanf(line, "IMPORT_HASH %llx", &hash) == 1) {
      if (outImportSettingsHash != nullptr) {
        *outImportSettingsHash = static_cast<std::uint64_t>(hash);
      }
      continue;
    }

    char platformTag[64] = {};
    if (std::sscanf(line, "PLATFORM %63s", platformTag) == 1) {
      if (outPlatformTag != nullptr) {
        *outPlatformTag = platformTag;
      }
      continue;
    }

    char depPath[kMaxCookStampLineBytes] = {};
    if (std::sscanf(line, "DEP_HASH %llx %1023[^\r\n]", &hash, depPath) == 2) {
      DependencyDigest dep{};
      dep.path = (schema >= 4U) ? stamp_joined_path(outputPath, depPath)
                                : std::string(depPath);
      dep.hash = static_cast<std::uint64_t>(hash);
      outDependencies->push_back(dep);
      continue;
    }

    if (std::sscanf(line, "OUTPUT %llx %1023[^\r\n]", &hash, depPath) == 2) {
      if ((schema >= 4U) &&
          !engine::content::cook_stamp_path_is_contained(depPath)) {
        // An output outside the stamp's directory was never written by
        // this packer: corrupt, so nothing it names is trusted or removed.
        std::fclose(file);
        return false;
      }
      if ((outOutputs != nullptr) && (schema >= 4U)) {
        add_listed_output(outputPath, names, depPath,
                          static_cast<std::uint64_t>(hash), outOutputs);
      } else if (outOutputs != nullptr) {
        OutputRecord record{};
        record.path = depPath;
        record.hash = static_cast<std::uint64_t>(hash);
        record.document = engine::content::cook_output_is_document(depPath);
        outOutputs->push_back(record);
      }
    }
  }

  std::fclose(file);
  return true;
}

bool dependency_digests_equal(const std::vector<DependencyDigest> &a,
                              const std::vector<DependencyDigest> &b) {
  if (a.size() != b.size()) {
    return false;
  }

  for (std::size_t i = 0U; i < a.size(); ++i) {
    if ((a[i].hash != b[i].hash) ||
        (normalized_os_path(a[i].path) != normalized_os_path(b[i].path))) {
      return false;
    }
  }

  return true;
}

bool recorded_local_id(const char *outputPath, std::uint64_t *localId) {
  char stampPath[512] = {};
  if (!make_cookstamp_path(outputPath, stampPath, sizeof(stampPath))) {
    return false;
  }
  // "ASSET <16 hex local id> <path relative to the stamp>".
  const std::string key = "ASSET ";
  constexpr std::size_t kIdDigits = engine::core::kHexU64Digits;
  const std::size_t pathAt = key.size() + kIdDigits + 1U;
  const std::string output = normalized_os_path(outputPath);
  const engine::content::StampedNames names =
      engine::content::read_stamped_names(outputPath);
  std::ifstream stamp(std::filesystem::path(stampPath), std::ios::binary);
  std::string line{};
  while (std::getline(stamp, line)) {
    if (!line.empty() && (line.back() == '\r')) {
      line.pop_back();
    }
    if ((line.size() > pathAt) && (line.compare(0U, key.size(), key) == 0) &&
        names_same_file(
            normalized_os_path(stamp_joined_path(
                outputPath, names.now(std::string_view(line).substr(pathAt)))),
            output)) {
      return engine::core::parse_hex_u64(line.data() + key.size(), kIdDigits,
                                         localId);
    }
  }
  return false;
}

bool output_is_current(const OutputRecord &record, bool verifyHash) {
  if (!file_exists(record.path.c_str())) {
    return false;
  }
  if (!verifyHash || record.document) {
    return true;
  }
  bool hashOk = false;
  const std::uint64_t currentHash =
      hash_file_contents(record.path.c_str(), &hashOk);
  return hashOk && (currentHash == record.hash);
}

bool stamp_names_source(const char *outputPath,
                        const engine::core::AssetGuid &source) {
  char stampPath[512] = {};
  return !engine::core::asset_guid_is_valid(source) ||
         (make_cookstamp_path(outputPath, stampPath, sizeof(stampPath)) &&
          (engine::content::cook_stamp_source(stampPath) == source));
}

std::string cooked_outputs_stem(const CookSource &source,
                                const char *outputPath) {
  const std::filesystem::path output(outputPath);
  // "knight.old.mesh" is named after knight.old or after knight, and only the
  // id recorded for it says which.
  const std::string outputStem = output.stem().string();
  std::uint64_t recorded = 0ULL;
  std::uint64_t named = 0ULL;
  if (stamp_names_source(outputPath, source.guid) &&
      recorded_local_id(outputPath, &recorded) &&
      cooked_output_local_id(outputStem, outputPath, &named) &&
      (named == recorded)) {
    return outputStem;
  }
  const std::string sourceStem =
      std::filesystem::path(source.path).stem().string();
  const std::string name = output.filename().string();
  return engine::content::cooked_sub_name(sourceStem, name).empty()
             ? std::string{}
             : sourceStem;
}

bool stamped_outputs_hold(const char *outputPath) {
  std::uint64_t sourceHash = 0ULL;
  std::vector<DependencyDigest> dependencies{};
  std::vector<OutputRecord> outputs{};
  return read_cook_stamp(outputPath, &sourceHash, &dependencies, nullptr,
                         nullptr, &outputs, nullptr, nullptr) &&
         std::all_of(
             outputs.begin(), outputs.end(), [](const OutputRecord &record) {
               return record.document || output_is_current(record, true);
             });
}

bool should_repack(const char *outputPath, std::uint64_t sourceHash,
                   const std::vector<DependencyDigest> &dependencies,
                   std::uint64_t importSettingsHash, const char *platformTag,
                   bool verifyOutputHashes) {
  if (!file_exists(outputPath)) {
    return true;
  }

  std::uint64_t previousSourceHash = 0ULL;
  std::vector<DependencyDigest> previousDependencies{};
  std::uint64_t previousImportHash = 0ULL;
  std::uint32_t previousToolVersion = 0U;
  std::vector<OutputRecord> previousOutputs{};
  std::string previousPlatformTag{};
  if (!read_cook_stamp(outputPath, &previousSourceHash, &previousDependencies,
                       &previousImportHash, &previousToolVersion,
                       &previousOutputs, &previousPlatformTag, nullptr)) {
    return true;
  }

  if (previousToolVersion != kCookToolVersion) {
    return true;
  }

  // The outputs of a set renamed outside the engine, and its stamp, name the
  // source and one another as they were called when they were cooked.
  if (engine::content::read_stamped_names(outputPath).renamed()) {
    return true;
  }

  if ((platformTag == nullptr) || (previousPlatformTag != platformTag)) {
    return true;
  }

  if (previousSourceHash != sourceHash) {
    return true;
  }

  if (previousImportHash != importSettingsHash) {
    return true;
  }

  if (previousOutputs.empty()) {
    return true;
  }

  for (const OutputRecord &record : previousOutputs) {
    if (!output_is_current(record, verifyOutputHashes)) {
      return true;
    }
  }

  return !dependency_digests_equal(previousDependencies, dependencies);
}

// Cooked ids must agree byte-for-byte with the runtime's — one shared
// implementation instead of a drifting duplicate.
std::uint64_t hash_path_to_asset_id(const char *path) {
  return engine::content::make_asset_id_from_path(path);
}


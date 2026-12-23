// Implements the authored source-side sidecar's path, reader and writer.
// The document is JSON with one field per line so two branches that both
// imported assets resolve their conflict per field rather than per file.

#include "engine/content/asset_sidecar.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "engine/content/asset_import_settings.h"
#include "engine/core/atomic_file.h"
#include "engine/core/file_read.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

namespace engine::content {
namespace {

constexpr const char *kLogChannel = "assets";
constexpr const char *kSidecarSuffix = ".meta";

/// Reads one optional field of an object, leaving `*out` at its default
/// when the field is absent; false only when it is present and will not
/// read as the expected type.
bool read_int_field(const core::JsonParser &parser,
                    const core::JsonValue &object, const char *name,
                    std::int32_t *out) noexcept {
  core::JsonValue field{};
  if (!parser.get_object_field(object, name, &field)) {
    return true;
  }
  std::int64_t wide = 0;
  if (!parser.as_int64(field, &wide)) {
    return false;
  }
  if ((wide < INT32_MIN) || (wide > INT32_MAX)) {
    return false;
  }
  *out = static_cast<std::int32_t>(wide);
  return true;
}

bool read_float_field(const core::JsonParser &parser,
                      const core::JsonValue &object, const char *name,
                      float *out) noexcept {
  core::JsonValue field{};
  if (!parser.get_object_field(object, name, &field)) {
    return true;
  }
  return parser.as_float(field, out);
}

bool read_bool_field(const core::JsonParser &parser,
                     const core::JsonValue &object, const char *name,
                     bool *out) noexcept {
  core::JsonValue field{};
  if (!parser.get_object_field(object, name, &field)) {
    return true;
  }
  return parser.as_bool(field, out);
}

/// Reads one optional string field that must be one of `names` (indexed
/// by the enum's value), leaving `*out` at its default when absent; false
/// when it is present and is not one of them.
template <typename Enum, std::size_t Count>
bool read_enum_field(const core::JsonParser &parser,
                     const core::JsonValue &object, const char *name,
                     const char *const (&names)[Count], Enum *out) noexcept {
  core::JsonValue field{};
  if (!parser.get_object_field(object, name, &field)) {
    return true;
  }
  char text[16] = {};
  if (!parser.copy_string_strict(field, text, sizeof(text))) {
    return false;
  }
  for (std::size_t i = 0U; i < Count; ++i) {
    if (std::strcmp(text, names[i]) == 0) {
      *out = static_cast<Enum>(i);
      return true;
    }
  }
  return false;
}

constexpr const char *kColorSpaceNames[] = {"auto", "srgb", "linear"};
constexpr const char *kFilterNames[] = {"linear", "nearest"};
constexpr const char *kWrapNames[] = {"repeat", "clamp"};

/// The settings kind of the asset a sidecar at `assetOsPath` belongs to.
ImportSettingsKind settings_kind_of(const char *assetOsPath) noexcept {
  return (assetOsPath != nullptr)
             ? import_settings_kind(classify_asset_path(assetOsPath).tag)
             : ImportSettingsKind::None;
}

/// Reports a sidecar the reader could not use, naming the file so the
/// author can go and look at it.
void log_sidecar_problem(const char *path, const char *problem) noexcept {
  if (path == nullptr) {
    return; // the writer reading back what it replaces stays quiet
  }
  char message[512] = {};
  std::snprintf(message, sizeof(message), "asset sidecar: %s: %s", path,
                problem);
  core::log_message(core::LogLevel::Error, kLogChannel, message);
}

/// The import settings blocks a sidecar carries: an asset's one, of its
/// own type, or a folder's, one per type it sets for the assets below it.
struct ImportBlocks final {
  bool hasMesh = false;
  MeshImportSettings mesh{};
  bool hasTexture = false;
  TextureImportSettings texture{};
  bool hasAudio = false;
  AudioImportSettings audio{};
};

/// Every kind that has settings, in the order a folder's blocks are
/// written.
constexpr ImportSettingsKind kSettingsKinds[] = {ImportSettingsKind::Mesh,
                                                 ImportSettingsKind::Texture,
                                                 ImportSettingsKind::Audio};

/// The key a folder's sidecar names a kind's block by.
const char *settings_kind_key(ImportSettingsKind kind) noexcept {
  switch (kind) {
  case ImportSettingsKind::Mesh:
    return "mesh";
  case ImportSettingsKind::Texture:
    return "texture";
  case ImportSettingsKind::Audio:
    return "audio";
  case ImportSettingsKind::None:
    break;
  }
  return nullptr;
}

/// Reads a mesh importSettings block's fields over `out`'s defaults.
bool read_mesh_block(const core::JsonParser &parser,
                     const core::JsonValue &block,
                     MeshImportSettings *out) noexcept {
  return read_int_field(parser, block, "meshIndex", &out->meshIndex) &&
         read_int_field(parser, block, "primitiveIndex",
                        &out->primitiveIndex) &&
         read_int_field(parser, block, "upAxis", &out->upAxis) &&
         read_float_field(parser, block, "scaleFactor", &out->scaleFactor) &&
         read_bool_field(parser, block, "generateNormals",
                         &out->generateNormals) &&
         read_bool_field(parser, block, "importAllPrimitives",
                         &out->importAllPrimitives) &&
         read_bool_field(parser, block, "primitivesAsSections",
                         &out->primitivesAsSections);
}

/// Reads a texture importSettings block's fields over `out`'s defaults.
bool read_texture_block(const core::JsonParser &parser,
                        const core::JsonValue &block,
                        TextureImportSettings *out) noexcept {
  return read_enum_field(parser, block, "colorSpace", kColorSpaceNames,
                         &out->colorSpace) &&
         read_bool_field(parser, block, "generateMips", &out->generateMips) &&
         read_enum_field(parser, block, "filter", kFilterNames,
                         &out->filter) &&
         read_enum_field(parser, block, "wrap", kWrapNames, &out->wrap);
}

/// Reads an audio importSettings block's fields over `out`'s defaults:
/// a sample rate of 0 keeps the file's rate; anything else is a rate a
/// sound can be resampled to.
bool read_audio_block(const core::JsonParser &parser,
                      const core::JsonValue &block,
                      AudioImportSettings *out) noexcept {
  std::int32_t sampleRate = 0;
  const bool read =
      read_int_field(parser, block, "sampleRate", &sampleRate) &&
      read_bool_field(parser, block, "forceMono", &out->forceMono) &&
      ((sampleRate == 0) ||
       ((sampleRate >= static_cast<std::int32_t>(kMinAudioImportSampleRate)) &&
        (sampleRate <= static_cast<std::int32_t>(kMaxAudioImportSampleRate))));
  out->sampleRate =
      static_cast<std::uint32_t>((sampleRate > 0) ? sampleRate : 0);
  return read;
}

/// Reads one kind's settings block, the object `block`, into `*out`.
/// Absent fields keep their defaults; false, logged against `path`, when a
/// field will not read or the block's version is one this build does not.
bool read_settings_block(const char *path, const core::JsonParser &parser,
                         ImportSettingsKind kind, const core::JsonValue &block,
                         ImportBlocks *out) noexcept {
  // The block's own version: absent is 1, and one newer than this build
  // reads is refused, as the sidecar's schema version is.
  std::int32_t blockVersion = 1;
  const std::uint32_t newestVersion =
      (kind == ImportSettingsKind::Mesh)      ? kMeshImportSettingsVersion
      : (kind == ImportSettingsKind::Texture) ? kTextureImportSettingsVersion
      : (kind == ImportSettingsKind::Audio)   ? kAudioImportSettingsVersion
                                              : 0U;
  if (!read_int_field(parser, block, "version", &blockVersion) ||
      (blockVersion < 1)) {
    log_sidecar_problem(path, "has an importSettings version that is not "
                              "a positive integer");
    return false;
  }
  bool read = false;
  switch (kind) {
  case ImportSettingsKind::None:
    log_sidecar_problem(path, "has importSettings, but its asset type has "
                              "no import settings");
    return false;
  case ImportSettingsKind::Mesh:
    read = read_mesh_block(parser, block, &out->mesh);
    out->hasMesh = true;
    break;
  case ImportSettingsKind::Texture:
    read = read_texture_block(parser, block, &out->texture);
    out->hasTexture = true;
    break;
  case ImportSettingsKind::Audio:
    read = read_audio_block(parser, block, &out->audio);
    out->hasAudio = true;
    break;
  }
  if (static_cast<std::uint32_t>(blockVersion) > newestVersion) {
    char problem[160] = {};
    std::snprintf(problem, sizeof(problem),
                  "has importSettings version %d, and this build reads %u",
                  static_cast<int>(blockVersion), newestVersion);
    log_sidecar_problem(path, problem);
    return false;
  }
  if (!read) {
    log_sidecar_problem(path, "has an importSettings field that will not "
                              "read; the settings are not guessed at");
    return false;
  }
  return true;
}

/// Unknown-key warnings logged this process; a newer build's key sits in
/// every sidecar, so past the first few the scan says so once.
std::size_t g_unknownKeyReports = 0U;
constexpr std::size_t kUnknownKeyReportsLogged = 16U;

struct UnknownKeyContext final {
  const char *path = nullptr;
};

void report_unknown_sidecar_key(const char *key, void *userData) noexcept {
  const auto *context = static_cast<const UnknownKeyContext *>(userData);
  ++g_unknownKeyReports;
  if (g_unknownKeyReports > kUnknownKeyReportsLogged) {
    if (g_unknownKeyReports == kUnknownKeyReportsLogged + 1U) {
      core::log_message(core::LogLevel::Warning, kLogChannel,
                        "asset sidecar: further keys this build does not "
                        "read are not listed");
    }
    return;
  }
  char message[640] = {};
  std::snprintf(message, sizeof(message),
                "asset sidecar: %s: key '%s' is not read by this build; a "
                "top-level key is kept when this build rewrites the sidecar",
                context->path, key);
  core::log_message(core::LogLevel::Warning, kLogChannel, message);
}

/// Names each member of a sidecar that no lookup read, as the scene loader
/// names a scene's: a newer build's key, or a typo.
void report_unknown_sidecar_keys(
    const char *path, const core::JsonValue &root,
    const core::JsonReadTracker &tracker) noexcept {
  UnknownKeyContext context{};
  context.path = path;
  static_cast<void>(core::json_visit_unread_members(
      root, tracker, &report_unknown_sidecar_key, &context));
}

} // namespace

bool is_asset_sidecar_path(const char *path) noexcept {
  if (path == nullptr) {
    return false;
  }
  const std::size_t length = std::strlen(path);
  const std::size_t suffixLength = std::strlen(kSidecarSuffix);
  return (length > suffixLength) &&
         (std::strcmp(path + (length - suffixLength), kSidecarSuffix) == 0);
}

bool asset_sidecar_path(const char *assetOsPath, char *out,
                        std::size_t capacity) noexcept {
  if ((out == nullptr) || (capacity == 0U)) {
    return false;
  }
  out[0] = '\0';
  if ((assetOsPath == nullptr) || (assetOsPath[0] == '\0')) {
    return false;
  }
  const int written =
      std::snprintf(out, capacity, "%s%s", assetOsPath, kSidecarSuffix);
  if ((written < 0) || (static_cast<std::size_t>(written) >= capacity)) {
    out[0] = '\0';
    return false;
  }
  return true;
}

namespace {

/// Reads a sidecar's text, already loaded from `path` (null: report
/// nothing), into `*out` (left untouched for every result but Ok). With a
/// tracker, every member the reader looks up is recorded in it, so the members
/// it never looked up are the ones this build does not know.
SidecarReadResult parse_sidecar(const char *path, ImportSettingsKind kind,
                                const char *text, std::size_t size,
                                core::JsonParser &parser,
                                core::JsonReadTracker *tracker,
                                AssetSidecar *out) noexcept {
  if (!parser.parse(text, size)) {
    log_sidecar_problem(path, "is not valid JSON");
    return SidecarReadResult::Malformed;
  }
  if ((tracker != nullptr) && tracker->reset_for(text, size)) {
    parser.set_read_tracker(tracker);
  }
  const core::JsonValue *root = parser.root();
  if ((root == nullptr) || (root->type != core::JsonValue::Type::Object)) {
    log_sidecar_problem(path, "is not a JSON object");
    return SidecarReadResult::Malformed;
  }

  const core::JsonValue *versionValue =
      parser.get_object_field(*root, "schemaVersion");
  std::uint32_t version = 0U;
  if ((versionValue == nullptr) ||
      !parser.as_uint(*versionValue, &version)) {
    log_sidecar_problem(path, "has no readable schemaVersion");
    return SidecarReadResult::Malformed;
  }
  if (version != kAssetSidecarSchemaVersion) {
    // A reader that meets an unknown version refuses the document rather
    // than guessing which fields still mean what they used to.
    char problem[128] = {};
    std::snprintf(problem, sizeof(problem),
                  "has schema version %u, and this build reads %u", version,
                  kAssetSidecarSchemaVersion);
    log_sidecar_problem(path, problem);
    return SidecarReadResult::Malformed;
  }

  const core::JsonValue *guidValue = parser.get_object_field(*root, "guid");
  char guidText[kAssetGuidTextLength + 1U] = {};
  if ((guidValue == nullptr) ||
      !parser.copy_string_strict(*guidValue, guidText, sizeof(guidText))) {
    log_sidecar_problem(path, "has no guid field");
    return SidecarReadResult::Malformed;
  }
  AssetGuid guid{};
  if (!parse_asset_guid(guidText, &guid)) {
    log_sidecar_problem(path, "has a guid that is not canonical UUID text");
    return SidecarReadResult::Malformed;
  }
  if (!asset_guid_is_valid(guid)) {
    log_sidecar_problem(path, "has the nil guid, which names no asset");
    return SidecarReadResult::Malformed;
  }

  // Absent means "not a folder": the flag is only written where it is
  // true, so an ordinary asset's sidecar stays two fields long.
  bool folder = false;
  const core::JsonValue *folderValue = parser.get_object_field(*root, "folder");
  if (folderValue != nullptr) {
    if (!parser.as_bool(*folderValue, &folder)) {
      log_sidecar_problem(path, "has a folder field that is not a boolean");
      return SidecarReadResult::Malformed;
    }
  }

  // Import settings are optional: a source with none cooks, or loads, at
  // the defaults (or its folders'). Present-but-malformed is refused rather
  // than defaulted, because silently using the defaults would throw away
  // what the author typed and look like it worked. An asset's block is
  // read as the settings of its own type; a folder's holds one block per
  // type, keyed by the type, for the assets below it.
  ImportBlocks blocks{};
  const core::JsonValue *settings =
      parser.get_object_field(*root, "importSettings");
  if (settings != nullptr) {
    if (settings->type != core::JsonValue::Type::Object) {
      log_sidecar_problem(path, "has an importSettings that is not an object");
      return SidecarReadResult::Malformed;
    }
    const core::JsonValue settingsValue = *settings;
    if (folder) {
      std::size_t typed = 0U;
      for (const ImportSettingsKind settingsKind : kSettingsKinds) {
        core::JsonValue block{};
        if (!parser.get_object_field(settingsValue,
                                     settings_kind_key(settingsKind), &block)) {
          continue;
        }
        ++typed;
        if (block.type != core::JsonValue::Type::Object) {
          log_sidecar_problem(path, "has a folder importSettings block that "
                                    "is not an object");
          return SidecarReadResult::Malformed;
        }
        if (!read_settings_block(path, parser, settingsKind, block, &blocks)) {
          return SidecarReadResult::Malformed;
        }
      }
      // A key naming no type is a typo, or a type this build does not
      // have; either way the settings under it would be silently lost.
      if (typed != parser.object_size(settingsValue)) {
        log_sidecar_problem(path, "has a folder importSettings key that is "
                                  "not mesh, texture or audio");
        return SidecarReadResult::Malformed;
      }
    } else if (!read_settings_block(path, parser, kind, settingsValue,
                                    &blocks)) {
      return SidecarReadResult::Malformed;
    }
  }

  // Labels are optional. Every one must be a valid label and distinct, and
  // there may be no more than the catalog holds: a label that does not fit
  // is refused, never shortened, because a shortened label is another one.
  AssetLabels labels{};
  const core::JsonValue *labelsValue = parser.get_object_field(*root, "labels");
  if (labelsValue != nullptr) {
    if (labelsValue->type != core::JsonValue::Type::Array) {
      log_sidecar_problem(path, "has a labels field that is not an array");
      return SidecarReadResult::Malformed;
    }
    const std::size_t count = parser.array_size(*labelsValue);
    if (count > AssetMetadata::kMaxTags) {
      log_sidecar_problem(path, "has more labels than an asset can carry");
      return SidecarReadResult::Malformed;
    }
    for (std::size_t i = 0U; i < count; ++i) {
      const core::JsonValue *element =
          parser.get_array_element(*labelsValue, i);
      char label[AssetMetadata::kMaxTagLength] = {};
      if ((element == nullptr) ||
          !parser.copy_string_strict(*element, label, sizeof(label)) ||
          !asset_label_is_valid(label) || asset_labels_has(labels, label) ||
          !asset_labels_add(&labels, label)) {
        log_sidecar_problem(path, "has a label that is not a distinct label "
                                  "of letters, digits, '_', '-' or '.' up to "
                                  "31 bytes");
        return SidecarReadResult::Malformed;
      }
    }
  }

  out->schemaVersion = version;
  out->guid = guid;
  out->folder = folder;
  out->hasMeshImport = blocks.hasMesh;
  out->meshImport = blocks.mesh;
  out->hasTextureImport = blocks.hasTexture;
  out->textureImport = blocks.texture;
  out->hasAudioImport = blocks.hasAudio;
  out->audioImport = blocks.audio;
  out->labels = labels;
  return SidecarReadResult::Ok;
}

/// A sidecar read from disk. Its text is in a buffer that the next one loaded
/// takes, static-sized rather than allocated: one is read for every asset in
/// the project on the editor's cold scan.
struct LoadedSidecar final {
  char path[1024] = {};
  const char *text = nullptr;
  std::size_t size = 0U;
  core::JsonParser parser{};
  core::JsonReadTracker tracker{};
};

/// Reads the sidecar beside `assetOsPath` into `loaded` and what it says into
/// `*out`. Only when `told` is what is wrong with it logged, and what this
/// build does not read tracked.
SidecarReadResult load_sidecar(const char *assetOsPath, bool told,
                               LoadedSidecar *loaded,
                               AssetSidecar *out) noexcept {
  if (!asset_sidecar_path(assetOsPath, loaded->path, sizeof(loaded->path))) {
    return SidecarReadResult::Malformed;
  }
  const char *const teller = told ? loaded->path : nullptr;
  static char buffer[kMaxAssetSidecarBytes] = {};
  switch (core::read_whole_file(loaded->path, buffer, sizeof(buffer),
                                &loaded->size)) {
  case core::FileReadResult::Ok:
    break;
  case core::FileReadResult::Absent:
    return SidecarReadResult::Absent;
  case core::FileReadResult::Unreadable:
    log_sidecar_problem(teller, "exists but could not be read; the identity on "
                                "disk is left untouched");
    return SidecarReadResult::Unreadable;
  case core::FileReadResult::TooLarge:
    log_sidecar_problem(teller, "is larger than a sidecar can be; the identity "
                                "on disk is left untouched");
    return SidecarReadResult::Unreadable;
  }
  loaded->text = buffer;
  return parse_sidecar(teller, settings_kind_of(assetOsPath), buffer,
                       loaded->size, loaded->parser,
                       told ? &loaded->tracker : nullptr, out);
}

} // namespace

SidecarReadResult read_asset_sidecar(const char *assetOsPath,
                                     AssetSidecar *out) noexcept {
  if (out == nullptr) {
    return SidecarReadResult::Malformed;
  }
  LoadedSidecar loaded{};
  const SidecarReadResult result =
      load_sidecar(assetOsPath, true, &loaded, out);
  if (result == SidecarReadResult::Ok) {
    report_unknown_sidecar_keys(loaded.path, *loaded.parser.root(),
                                loaded.tracker);
  }
  return result;
}

AssetGuid asset_sidecar_guid(const char *assetOsPath) noexcept {
  LoadedSidecar loaded{};
  AssetSidecar sidecar{};
  static_cast<void>(load_sidecar(assetOsPath, false, &loaded, &sidecar));
  return sidecar.guid;
}

namespace {

/// A sidecar document built one append at a time; `written` goes negative
/// once anything fails to fit, and every later append does nothing.
struct SidecarText final {
  char *buffer = nullptr;
  std::size_t capacity = 0U;
  int written = 0;

  template <typename... Args>
  void append(const char *format, Args... args) noexcept {
    if (written < 0) {
      return;
    }
    const int more =
        std::snprintf(buffer + written,
                      capacity - static_cast<std::size_t>(written), format,
                      args...);
    if ((more < 0) ||
        (static_cast<std::size_t>(written + more) >= capacity)) {
      written = -1;
      return;
    }
    written += more;
  }
};

/// Appends a mesh block's fields, each on its own line at `indent`.
void append_mesh_fields(SidecarText &text, const MeshImportSettings &mesh,
                        const char *indent) noexcept {
  text.append("\n%s\"meshIndex\": %d,"
              "\n%s\"primitiveIndex\": %d,"
              "\n%s\"scaleFactor\": %.9g,"
              "\n%s\"upAxis\": %d,"
              "\n%s\"generateNormals\": %s",
              indent, static_cast<int>(mesh.meshIndex), indent,
              static_cast<int>(mesh.primitiveIndex), indent,
              static_cast<double>(mesh.scaleFactor), indent,
              static_cast<int>(mesh.upAxis), indent,
              mesh.generateNormals ? "true" : "false");
  // Each written only when it is not its default, so a sidecar that never
  // set it keeps its bytes.
  if (!mesh.importAllPrimitives) {
    text.append(",\n%s\"importAllPrimitives\": false", indent);
  }
  if (mesh.primitivesAsSections) {
    text.append(",\n%s\"primitivesAsSections\": true", indent);
  }
}

/// Writes the import settings blocks, one field per line, so a merge
/// between two branches that each tuned one setting resolves to both
/// edits rather than one winning. A folder's blocks nest one level
/// deeper, under their type's key.
void append_import_blocks(SidecarText &text,
                          const AssetSidecar &sidecar) noexcept {
  const char *const indent = sidecar.folder ? "      " : "    ";
  const char *const close = sidecar.folder ? "\n    }" : "\n  }";
  bool opened = false;
  const auto open_block = [&](ImportSettingsKind blockKind) noexcept {
    if (!sidecar.folder) {
      text.append("%s", ",\n  \"importSettings\": {");
      return;
    }
    text.append("%s\n    \"%s\": {",
                opened ? "," : ",\n  \"importSettings\": {",
                settings_kind_key(blockKind));
    opened = true;
  };
  if (sidecar.hasMeshImport) {
    open_block(ImportSettingsKind::Mesh);
    append_mesh_fields(text, sidecar.meshImport, indent);
    text.append("%s", close);
  }
  if (sidecar.hasTextureImport) {
    const TextureImportSettings &texture = sidecar.textureImport;
    open_block(ImportSettingsKind::Texture);
    text.append("\n%s\"colorSpace\": \"%s\","
                "\n%s\"generateMips\": %s,"
                "\n%s\"filter\": \"%s\","
                "\n%s\"wrap\": \"%s\"%s",
                indent,
                kColorSpaceNames[static_cast<std::size_t>(texture.colorSpace)],
                indent, texture.generateMips ? "true" : "false", indent,
                kFilterNames[static_cast<std::size_t>(texture.filter)], indent,
                kWrapNames[static_cast<std::size_t>(texture.wrap)], close);
  }
  if (sidecar.hasAudioImport) {
    open_block(ImportSettingsKind::Audio);
    text.append("\n%s\"sampleRate\": %u,"
                "\n%s\"forceMono\": %s%s",
                indent, static_cast<unsigned>(sidecar.audioImport.sampleRate),
                indent, sidecar.audioImport.forceMono ? "true" : "false",
                close);
  }
  if (opened) {
    text.append("%s", "\n  }");
  }
}

/// Writes the labels, one per line, so labels two branches added both
/// survive a merge. False, after logging, for a label that is not valid.
bool append_labels(SidecarText &text, const AssetLabels &labels,
                   const char *path) noexcept {
  if (labels.count == 0U) {
    return true;
  }
  text.append("%s", ",\n  \"labels\": [");
  for (std::size_t i = 0U; i < labels.count; ++i) {
    const char *label = labels.names[i].data();
    if (!asset_label_is_valid(label)) {
      log_sidecar_problem(path, "was not written: it carries a label that "
                                "is not a valid label");
      return false;
    }
    text.append("\n    \"%s\"%s", label,
                (i + 1U < labels.count) ? "," : "");
  }
  text.append("%s", "\n  ]");
  return true;
}

/// Carries the members of the sidecar on disk that this build does not
/// read, so an older build relabelling an asset never erases what a
/// newer one wrote there, as Unity keeps fields its types do not know.
void append_carried_members(SidecarText &text, const char *path,
                            ImportSettingsKind kind) noexcept {
  static char previous[kMaxAssetSidecarBytes] = {};
  std::size_t previousSize = 0U;
  if (core::read_whole_file(path, previous, sizeof(previous), &previousSize) !=
      core::FileReadResult::Ok) {
    return;
  }
  core::JsonParser parser{};
  core::JsonReadTracker tracker{};
  AssetSidecar ignored{};
  if (parse_sidecar(nullptr, kind, previous, previousSize, parser, &tracker,
                    &ignored) != SidecarReadResult::Ok) {
    return;
  }
  const auto carry = [](const char *key, std::size_t keyLength,
                        const char *value, std::size_t valueLength,
                        void *userData) noexcept {
    static_cast<SidecarText *>(userData)->append(
        ",\n  \"%.*s\": %.*s", static_cast<int>(keyLength), key,
        static_cast<int>(valueLength), value);
  };
  static_cast<void>(core::json_visit_unread_top_level_members(
      parser, *parser.root(), tracker, carry, &text));
}

/// A sidecar's text, in a buffer the next one composed takes; `size` is 0
/// when it could not be composed.
struct SidecarDocument final {
  const char *text = nullptr;
  std::size_t size = 0U;
};

/// Composes the sidecar of the asset at `assetOsPath`, whose own path goes
/// into `path`. Logs why it could not.
SidecarDocument compose_sidecar(const char *assetOsPath,
                                const AssetSidecar &sidecar, char *path,
                                std::size_t pathSize) noexcept {
  if (!asset_sidecar_path(assetOsPath, path, pathSize)) {
    return {};
  }
  if (!asset_guid_is_valid(sidecar.guid)) {
    log_sidecar_problem(path, "was not written: a sidecar must carry a real "
                              "identity, and this one is nil");
    return {};
  }
  char guidText[kAssetGuidTextLength + 1U] = {};
  if (!format_asset_guid(sidecar.guid, guidText, sizeof(guidText))) {
    return {};
  }
  const ImportSettingsKind kind = settings_kind_of(assetOsPath);
  if (!sidecar.folder &&
      ((sidecar.hasMeshImport && (kind != ImportSettingsKind::Mesh)) ||
       (sidecar.hasTextureImport && (kind != ImportSettingsKind::Texture)) ||
       (sidecar.hasAudioImport && (kind != ImportSettingsKind::Audio)))) {
    log_sidecar_problem(path, "was not written: it carries import settings "
                              "for another type of asset");
    return {};
  }

  // Hand-built rather than routed through JsonWriter: the whole point of
  // the layout is one field per line, so a merge between two branches
  // that both imported assets resolves per field. Static, as the reader's
  // buffer is: sidecars are written on the editor's and packer's single
  // thread.
  static char document[kMaxAssetSidecarBytes] = {};
  SidecarText text{document, sizeof(document), 0};
  text.append("{\n  \"schemaVersion\": %u,\n  \"guid\": \"%s\"",
              kAssetSidecarSchemaVersion, guidText);
  if (sidecar.folder) {
    text.append("%s", ",\n  \"folder\": true");
  }
  append_import_blocks(text, sidecar);
  if (!append_labels(text, sidecar.labels, path)) {
    return {};
  }
  append_carried_members(text, path, kind);
  text.append("%s", "\n}\n");
  if (text.written <= 0) {
    log_sidecar_problem(path, "was not written: it would not fit in a "
                              "sidecar; the previous one is left as it was");
    return {};
  }
  return SidecarDocument{document, static_cast<std::size_t>(text.written)};
}

} // namespace

bool write_asset_sidecar(const char *assetOsPath,
                         const AssetSidecar &sidecar) noexcept {
  char path[1024] = {};
  const SidecarDocument document =
      compose_sidecar(assetOsPath, sidecar, path, sizeof(path));
  if (document.size == 0U) {
    return false;
  }
  if (!core::atomic_write_file(path, document.text, document.size)) {
    log_sidecar_problem(path, "could not be written; the previous identity is "
                              "left as it was");
    return false;
  }
  return true;
}

SidecarCreateResult create_asset_sidecar(const char *assetOsPath,
                                         const AssetSidecar &sidecar) noexcept {
  char path[1024] = {};
  const SidecarDocument document =
      compose_sidecar(assetOsPath, sidecar, path, sizeof(path));
  if (document.size == 0U) {
    return SidecarCreateResult::Failed;
  }
  core::AtomicFileWriter writer{};
  const bool staged = writer.begin(path) &&
                      writer.write(document.text, document.size) &&
                      writer.prepare();
  if (staged && core::os_file_exists(path)) {
    writer.abort();
    return SidecarCreateResult::AlreadyThere;
  }
  if (!staged || !writer.commit()) {
    log_sidecar_problem(path, "could not be written, so the asset has no "
                              "identity yet");
    return SidecarCreateResult::Failed;
  }
  return SidecarCreateResult::Created;
}

bool replace_asset_sidecar_guid(const char *assetOsPath,
                                const AssetGuid &guid) noexcept {
  LoadedSidecar loaded{};
  AssetSidecar had{};
  core::JsonValue field{};
  const char *old = nullptr;
  std::size_t oldLength = 0U;
  char text[kAssetGuidTextLength + 1U] = {};
  if (!asset_guid_is_valid(guid) ||
      !format_asset_guid(guid, text, sizeof(text)) ||
      (load_sidecar(assetOsPath, false, &loaded, &had) !=
       SidecarReadResult::Ok) ||
      !loaded.parser.get_object_field(*loaded.parser.root(), "guid", &field) ||
      !loaded.parser.as_string(field, &old, &oldLength)) {
    return false;
  }
  const std::size_t before = static_cast<std::size_t>(old - loaded.text);
  const char *const rest = old + oldLength;
  core::AtomicFileWriter writer{};
  if (!writer.begin(loaded.path) || !writer.write(loaded.text, before) ||
      !writer.write(text, kAssetGuidTextLength) ||
      !writer.write(rest, loaded.size - before - oldLength) ||
      !writer.commit()) {
    log_sidecar_problem(loaded.path, "could not be written; the previous "
                                     "identity is left as it was");
    return false;
  }
  return true;
}

} // namespace engine::content

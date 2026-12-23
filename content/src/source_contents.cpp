// Implements the reader of a model source's recorded contents declared in
// source_contents.h.

#include "engine/content/source_contents.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "engine/content/asset_catalog.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/content/asset_type_table.h"
#include "engine/core/file_read.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

namespace engine::content {

namespace {

/// A .cookmeta listing kMaxSourceContentsEntries entries of full-length
/// names and paths stays well under this.
constexpr std::size_t kMaxCookmetaBytes = 512U * 1024U;

using core::JsonParser;
using core::JsonValue;

/// Copies the display name at `key`, cutting a long one and noting it in
/// `cut`; an absent name is empty, a non-string one malformed.
bool read_name(const JsonParser &parser, const JsonValue &entry,
               const char *key, char (&out)[kSourceContentsNameBytes],
               bool *cut) noexcept {
  JsonValue value{};
  if (!parser.get_object_field(entry, key, &value)) {
    return true;
  }
  std::size_t required = 0U;
  if (!parser.copy_string(value, out, sizeof(out), &required)) {
    return false;
  }
  *cut = *cut || (required >= sizeof(out));
  return true;
}

/// Copies the path or reason at `key` whole; false when present and not a
/// string that fits. `present` reports whether the member was there.
bool read_whole(const JsonParser &parser, const JsonValue &object,
                const char *key, char (&out)[kSourceContentsPathBytes],
                bool *present) noexcept {
  JsonValue value{};
  *present = parser.get_object_field(object, key, &value);
  return !*present || parser.copy_string_strict(value, out, sizeof(out));
}

bool read_entry(const JsonParser &parser, const JsonValue &entry,
                SourceContentsEntry *out, bool *cut) noexcept {
  JsonValue mesh{};
  JsonValue primitive{};
  bool hasOutput = false;
  bool hasReason = false;
  return (entry.type == JsonValue::Type::Object) &&
         parser.get_object_field(entry, kSourceEntryMeshKey, &mesh) &&
         parser.as_uint(mesh, &out->mesh) &&
         parser.get_object_field(entry, kSourceEntryPrimitiveKey,
                                 &primitive) &&
         parser.as_uint(primitive, &out->primitive) &&
         read_name(parser, entry, kSourceEntryMeshNameKey, out->meshName,
                   cut) &&
         read_name(parser, entry, kSourceEntryMaterialKey, out->material,
                   cut) &&
         read_whole(parser, entry, kSourceEntryOutputKey, out->output,
                    &hasOutput) &&
         read_whole(parser, entry, kSourceEntryNotImportedKey,
                    out->notImported, &hasReason) &&
         (hasOutput != hasReason) &&
         ((out->output[0] != '\0') || (out->notImported[0] != '\0'));
}

/// Reads the record of the parsed .cookmeta `root` into `out`.
SourceContents::State read_record(const JsonParser &parser,
                                  const JsonValue &root,
                                  SourceContents *out) noexcept {
  JsonValue list{};
  if (!parser.get_object_field(root, kSourceContentsKey, &list)) {
    return SourceContents::State::NotRecorded;
  }
  const std::size_t count = parser.array_size(list);
  JsonValue omitted{};
  bool hasPrefab = false;
  if ((list.type != JsonValue::Type::Array) ||
      (count > kMaxSourceContentsEntries) ||
      (parser.get_object_field(root, kSourceContentsOmittedKey, &omitted) &&
       !parser.as_uint(omitted, &out->omitted)) ||
      !read_whole(parser, root, kModelPrefabKey, out->modelPrefab,
                  &hasPrefab)) {
    return SourceContents::State::Malformed;
  }
  bool cut = false;
  JsonValue entry{};
  for (std::size_t index = 0U; index < count; ++index) {
    if (!parser.get_array_element(list, index, &entry) ||
        !read_entry(parser, entry, &out->entries[index], &cut)) {
      return SourceContents::State::Malformed;
    }
  }
  if (cut) {
    core::log_message(core::LogLevel::Warning, "content",
                      "source contents: a mesh or material name is longer "
                      "than the inspector shows, and is cut");
  }
  out->count = static_cast<std::uint32_t>(count);
  return SourceContents::State::Valid;
}

/// Clears `out` in place: the record is too large for a temporary.
void reset(SourceContents *out) noexcept {
  out->state = SourceContents::State::Missing;
  out->count = 0U;
  out->omitted = 0U;
  std::memset(out->modelPrefab, 0, sizeof(out->modelPrefab));
  for (SourceContentsEntry &entry : out->entries) {
    entry = SourceContentsEntry{};
  }
}

} // namespace

bool read_source_contents(const char *cookmetaPath,
                          SourceContents *out) noexcept {
  if (out == nullptr) {
    return false;
  }
  reset(out);
  std::unique_ptr<char[]> text(new (std::nothrow) char[kMaxCookmetaBytes]);
  if ((cookmetaPath == nullptr) || (text == nullptr)) {
    out->state = SourceContents::State::Unreadable;
    return false;
  }
  std::size_t size = 0U;
  switch (core::read_whole_file(cookmetaPath, text.get(), kMaxCookmetaBytes,
                                &size)) {
  case core::FileReadResult::Ok:
    break;
  case core::FileReadResult::Absent:
    out->state = SourceContents::State::Missing;
    return false;
  case core::FileReadResult::Unreadable:
  case core::FileReadResult::TooLarge:
    out->state = SourceContents::State::Unreadable;
    return false;
  }
  JsonParser parser{};
  const SourceContents::State state =
      (parser.parse(text.get(), size) && (parser.root() != nullptr) &&
       (parser.root()->type == JsonValue::Type::Object))
          ? read_record(parser, *parser.root(), out)
          : SourceContents::State::Malformed;
  if (state != SourceContents::State::Valid) {
    reset(out);
  }
  out->state = state;
  return state == SourceContents::State::Valid;
}

std::uint64_t primary_output_local_id(AssetTypeTag tag) noexcept {
  const AssetTypeDescriptor &type = asset_type_descriptor(tag);
  // The suffix without its dot is the sub-name the cook gives the output.
  return (type.cookedSuffixCount > 0U)
             ? asset_local_id(type.cookedSuffixes[0] + 1)
             : 0U;
}

bool find_primary_output_os_path(const AssetCatalog *catalog,
                                 const char *sourceOsPath, char *out,
                                 std::size_t size) noexcept {
  if ((out == nullptr) || (size == 0U)) {
    return false;
  }
  out[0] = '\0';
  if ((catalog == nullptr) || (sourceOsPath == nullptr)) {
    return false;
  }
  const AssetClassification classification = classify_asset_path(sourceOsPath);
  const std::uint64_t localId = primary_output_local_id(classification.tag);
  AssetSidecar sidecar{};
  if (!classification.source || (localId == 0U) ||
      (read_asset_sidecar(sourceOsPath, &sidecar) != SidecarReadResult::Ok)) {
    return false;
  }
  const AssetMetadata *primary =
      find_asset_metadata_by_ref(catalog, AssetRef{sidecar.guid, localId});
  if ((primary == nullptr) ||
      !core::vfs_resolve_os_path(primary->filePath.data(), out, size)) {
    out[0] = '\0';
    return false;
  }
  return true;
}

bool read_source_contents_of(const AssetCatalog *catalog,
                             const char *sourceOsPath,
                             SourceContents *out) noexcept {
  if (out == nullptr) {
    return false;
  }
  char cookedPath[kSourceContentsPathBytes] = {};
  char cookmetaPath[kSourceContentsPathBytes + 16U] = {};
  if (!find_primary_output_os_path(catalog, sourceOsPath, cookedPath,
                                   sizeof(cookedPath))) {
    reset(out);
    return false;
  }
  const int written = std::snprintf(cookmetaPath, sizeof(cookmetaPath),
                                    "%s.cookmeta", cookedPath);
  if ((written <= 0) ||
      (static_cast<std::size_t>(written) >= sizeof(cookmetaPath))) {
    reset(out);
    return false;
  }
  return read_source_contents(cookmetaPath, out);
}

} // namespace engine::content

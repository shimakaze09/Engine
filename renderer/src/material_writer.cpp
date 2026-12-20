// Implements JSON material asset saving for the Engine renderer system.

#include "engine/renderer/material_writer.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

#include "engine/content/asset_ref_json.h"
#include "engine/core/atomic_file.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/material_inheritance.h"
#include "engine/renderer/material_loader.h"

namespace engine::renderer {

namespace {

constexpr const char *kMaterialLogChannel = "material";

/// Logs a material save failure with the offending path; always false.
bool log_save_error(const char *virtualPath, const char *message) noexcept {
  char buffer[512] = {};
  std::snprintf(buffer, sizeof(buffer), "material save failed, %s: %s",
                (virtualPath != nullptr) ? virtualPath : "<null>",
                (message != nullptr) ? message : "unknown error");
  core::log_message(core::LogLevel::Error, kMaterialLogChannel, buffer);
  return false;
}

/// The shadingModel spelling the loader parses. Written for every
/// material, including the physically-based default, so a reader never
/// has to infer which model a file meant.
const char *shading_model_to_string(ShadingModel model) noexcept {
  switch (model) {
  case ShadingModel::Pbr:
    return "pbr";
  case ShadingModel::Toon:
    return "toon";
  case ShadingModel::Unlit:
    return "unlit";
  }
  return "pbr";
}

const char *alpha_mode_to_string(AlphaMode mode) noexcept {
  switch (mode) {
  case AlphaMode::Opaque:
    return "opaque";
  case AlphaMode::Mask:
    return "mask";
  case AlphaMode::Blend:
    return "blend";
  }
  return "opaque";
}

/// One overload per material field type, so the field table can write
/// every field through one name.
void write_field(core::JsonWriter *writer, const char *key,
                 const math::Vec3 &value) noexcept {
  writer->begin_array(key);
  writer->write_float_value(value.x);
  writer->write_float_value(value.y);
  writer->write_float_value(value.z);
  writer->end_array();
}
void write_field(core::JsonWriter *writer, const char *key,
                 const math::Vec2 &value) noexcept {
  writer->begin_array(key);
  writer->write_float_value(value.x);
  writer->write_float_value(value.y);
  writer->end_array();
}
void write_field(core::JsonWriter *writer, const char *key,
                 float value) noexcept {
  writer->write_float(key, value);
}
void write_field(core::JsonWriter *writer, const char *key,
                 ShadingModel value) noexcept {
  writer->write_string(key, shading_model_to_string(value));
}
void write_field(core::JsonWriter *writer, const char *key,
                 AlphaMode value) noexcept {
  writer->write_string(key, alpha_mode_to_string(value));
}

/// Writes the fields `written` names (material_field bits) from `params`,
/// in document order.
void write_material_fields(core::JsonWriter *writer, const Material &params,
                           std::uint16_t written) noexcept {
#define ENGINE_MATERIAL_WRITE_PARAM(name, member, key)                         \
  if ((written & material_field::k##name) != 0U) {                             \
    write_field(writer, key, params.member);                                   \
  }
  ENGINE_MATERIAL_PARAM_FIELDS(ENGINE_MATERIAL_WRITE_PARAM)
#undef ENGINE_MATERIAL_WRITE_PARAM
}

/// Writes `key` as the persistent identity of the asset behind `id`;
/// false, logged against the material, when the catalog holds no
/// identity for it. A save that wrote a path, or nothing, in its place
/// would lose the reference the next time the file moved or loaded.
bool write_catalogued_ref(core::JsonWriter *writer,
                          const content::AssetCatalog *catalog, const char *key,
                          content::AssetId id,
                          const char *virtualPath) noexcept {
  const content::AssetMetadata *metadata = find_asset_metadata(catalog, id);
  if ((metadata == nullptr) || !core::asset_ref_is_valid(metadata->ref)) {
    char message[160] = {};
    std::snprintf(message, sizeof(message),
                  "%s names an asset with no persistent identity", key);
    return log_save_error(virtualPath, message);
  }
  content::write_asset_ref(*writer, key, metadata->ref);
  return true;
}

/// One texture slot as a document writes it: its texture, whether an
/// empty slot clears one the parent fills, and whether it samples the
/// mesh's second UV set.
struct SlotWrite final {
  content::AssetId texture = content::kInvalidAssetId;
  bool clearsInherited = false;
  bool secondUvSet = false;
};

/// Writes one texture-slot key if its asset id is set: the texture's
/// reference, or {"texture": <reference>, "uvSet": 1} for a slot on the
/// second UV set, so a slot on the first is written as it always was.
/// False when the id is set but carries no identity (a save must not
/// silently drop or corrupt a texture reference).
bool write_texture_slot(core::JsonWriter *writer,
                        const content::AssetCatalog *catalog, const char *key,
                        const SlotWrite &slot,
                        const char *virtualPath) noexcept {
  if (slot.texture == content::kInvalidAssetId) {
    // A child that empties a slot its parent fills says so, or the next
    // load would inherit the parent's texture straight back.
    if (slot.clearsInherited) {
      writer->write_null(key);
    }
    return true;
  }
  if (!slot.secondUvSet) {
    return write_catalogued_ref(writer, catalog, key, slot.texture,
                                virtualPath);
  }
  writer->write_key(key);
  writer->begin_object();
  const bool written = write_catalogued_ref(writer, catalog, "texture",
                                            slot.texture, virtualPath);
  writer->write_uint("uvSet", 1U);
  writer->end_object();
  return written;
}

/// Writes "program" when `written` names it: the authored surface's
/// identity, or, in a child clearing its parent's, null. A material with
/// neither writes no key, so a preset-shaded document stays as it was.
/// False when the program has no identity.
bool write_program(core::JsonWriter *writer,
                   const content::AssetCatalog *catalog, const Material &params,
                   std::uint16_t written, bool hasParent,
                   const char *virtualPath) noexcept {
  if ((written & material_field::kProgram) == 0U) {
    return true;
  }
  if (params.program == content::kInvalidAssetId) {
    if (hasParent) {
      writer->write_null("program");
    }
    return true;
  }
  return write_catalogued_ref(writer, catalog, "program", params.program,
                              virtualPath);
}

/// Writes one slot of a document with no catalog behind it: `ref`, or
/// {"texture": `ref`, "uvSet": 1} on the second UV set; nothing for a nil
/// ref.
void write_texture_ref(core::JsonWriter &writer, const char *key,
                       const core::AssetRef &ref, bool secondUvSet) noexcept {
  if (!core::asset_ref_is_valid(ref)) {
    return;
  }
  if (!secondUvSet) {
    content::write_asset_ref(writer, key, ref);
    return;
  }
  writer.write_key(key);
  writer.begin_object();
  content::write_asset_ref(writer, "texture", ref);
  writer.write_uint("uvSet", 1U);
  writer.end_object();
}

/// Writes the texture slots `written` names, from `textureSlots`; a child
/// names an emptied slot as null. False when a texture has no identity.
bool write_texture_slots(core::JsonWriter *writer,
                         const content::AssetCatalog *catalog,
                         const MaterialTextureSlots &textureSlots,
                         std::uint16_t written, bool hasParent,
                         const char *virtualPath) noexcept {
  // An inherited slot is the parent's to write; this document names only
  // the slots it overrides.
  const auto writes = [written](std::uint16_t bit) noexcept {
    return (written & bit) != 0U;
  };
  MaterialTextureSlots ownSlots{};
  bool hasAnyTexture = false;
#define ENGINE_MATERIAL_OWN_SLOT(name, slot, handle, key)                      \
  if (writes(material_field::k##name)) {                                       \
    ownSlots.slot = textureSlots.slot;                                         \
    hasAnyTexture = hasAnyTexture || hasParent ||                              \
                    (ownSlots.slot != content::kInvalidAssetId);               \
  }
  ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_OWN_SLOT)
#undef ENGINE_MATERIAL_OWN_SLOT
  if (!hasAnyTexture) {
    return true;
  }
  bool textureSlotsOk = true;
  writer->write_key("textures");
  writer->begin_object();
#define ENGINE_MATERIAL_WRITE_TEXTURE(name, slot, handle, key)                 \
  textureSlotsOk =                                                             \
      textureSlotsOk &&                                                        \
      write_texture_slot(                                                      \
          writer, catalog, key,                                                \
          SlotWrite{ownSlots.slot,                                             \
                    hasParent && writes(material_field::k##name),              \
                    (textureSlots.secondUvSet & texture_uv::k##name) != 0U},   \
          virtualPath);
  ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_WRITE_TEXTURE)
#undef ENGINE_MATERIAL_WRITE_TEXTURE
  writer->end_object();
  return textureSlotsOk;
}

/// Writes one authored value by its kind: a number, an array of its
/// components, a texture's identity, or null.
bool write_parameter(core::JsonWriter *writer,
                     const content::AssetCatalog *catalog,
                     const AuthoredParameter &value,
                     const char *virtualPath) noexcept {
  const char *key = value.name.data();
  const std::size_t components = authored_parameter_components(value.kind);
  if (value.kind == AuthoredParameterKind::Texture) {
    return write_catalogued_ref(writer, catalog, key, value.texture,
                                virtualPath);
  }
  if (value.kind == AuthoredParameterKind::Cleared) {
    writer->write_null(key);
  } else if (components == 1U) {
    writer->write_float(key, value.value.x);
  } else {
    const float all[4] = {value.value.x, value.value.y, value.value.z,
                          value.value.w};
    writer->begin_array(key);
    for (std::size_t i = 0U; i < components; ++i) {
      writer->write_float_value(all[i]);
    }
    writer->end_array();
  }
  return true;
}

/// Writes the material's own parameter values, if any, under
/// "parameters", by name in byte order so the document is the same
/// whatever order they were authored in. False when a texture value's
/// texture has no identity.
bool write_parameters(core::JsonWriter *writer,
                      const content::AssetCatalog *catalog,
                      const MaterialParameterValues *values,
                      const char *virtualPath) noexcept {
  if ((values == nullptr) || (values->count == 0U) ||
      (values->count > kMaxProgramParameters)) {
    return true;
  }
  std::array<const AuthoredParameter *, kMaxProgramParameters> sorted{};
  for (std::size_t i = 0U; i < values->count; ++i) {
    sorted[i] = &values->entries[i];
  }
  std::sort(sorted.begin(), sorted.begin() + values->count,
            [](const AuthoredParameter *a, const AuthoredParameter *b) {
              return std::strcmp(a->name.data(), b->name.data()) < 0;
            });
  bool ok = true;
  writer->write_key("parameters");
  writer->begin_object();
  for (std::size_t i = 0U; ok && (i < values->count); ++i) {
    ok = write_parameter(writer, catalog, *sorted[i], virtualPath);
  }
  writer->end_object();
  return ok;
}

/// Looks up every key this writer writes itself, through the same field
/// tables the reader reads by, so a tracker set on `parser` marks exactly
/// those. "parameters" is among them only when this save writes the
/// material's values; otherwise they are carried verbatim.
void mark_known_material_keys(const core::JsonParser &parser,
                              const core::JsonValue &root,
                              bool parametersWritten) noexcept {
  core::JsonValue value{};
  static_cast<void>(parser.get_object_field(root, "version", &value));
  static_cast<void>(parser.get_object_field(root, "parent", &value));
  static_cast<void>(parser.get_object_field(root, "program", &value));
#define ENGINE_MATERIAL_MARK_PARAM(name, member, key)                          \
  static_cast<void>(parser.get_object_field(root, key, &value));
  ENGINE_MATERIAL_PARAM_FIELDS(ENGINE_MATERIAL_MARK_PARAM)
#undef ENGINE_MATERIAL_MARK_PARAM
  if (parametersWritten) {
    static_cast<void>(parser.get_object_field(root, "parameters", &value));
  }
  core::JsonValue textures{};
  if (parser.get_object_field(root, "textures", &textures)) {
#define ENGINE_MATERIAL_MARK_TEXTURE(name, slot, handle, key)                  \
  static_cast<void>(parser.get_object_field(textures, key, &value));
    ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_MARK_TEXTURE)
#undef ENGINE_MATERIAL_MARK_TEXTURE
  }
}

void carry_member(const char *key, std::size_t keyLength, const char *value,
                  std::size_t valueLength, void *userData) noexcept {
  static_cast<core::JsonWriter *>(userData)->write_raw_member(
      key, keyLength, value, valueLength);
}

/// Carries every top-level member of the material on disk that this
/// writer does not write into `writer`, so an older build saving the
/// material never erases what a newer one wrote there.
void carry_unknown_material_members(const char *virtualPath,
                                    core::JsonWriter *writer,
                                    bool parametersWritten) noexcept {
  if (!core::vfs_file_exists(virtualPath)) {
    return;
  }
  char *previous = nullptr;
  std::size_t size = 0U;
  if (!core::vfs_read_text(virtualPath, &previous, &size)) {
    return;
  }
  core::JsonParser parser{};
  core::JsonReadTracker tracker{};
  if (parser.parse(previous, size) && tracker.reset_for(previous, size) &&
      (parser.root()->type == core::JsonValue::Type::Object)) {
    parser.set_read_tracker(&tracker);
    const core::JsonValue root = *parser.root();
    mark_known_material_keys(parser, root, parametersWritten);
    parser.set_read_tracker(nullptr);
    static_cast<void>(core::json_visit_unread_top_level_members(
        parser, root, tracker, &carry_member, writer));
  }
  core::vfs_free(previous);
}

} // namespace

bool find_material_parent_virtual_path(const content::AssetCatalog *catalog,
                                       content::AssetId materialId,
                                       char *outPath,
                                       std::size_t outPathCapacity) noexcept {
  if ((catalog == nullptr) || (outPath == nullptr) || (outPathCapacity == 0U)) {
    return false;
  }

  const content::AssetMetadata *parent = find_asset_metadata(
      catalog, find_material_parent_id(catalog, materialId));
  if (parent == nullptr) {
    return false;
  }
  const std::size_t pathLength = std::strlen(parent->filePath.data());
  if (pathLength >= outPathCapacity) {
    return false;
  }
  std::memcpy(outPath, parent->filePath.data(), pathLength + 1U);
  return true;
}

void write_material_document(core::JsonWriter &writer, const Material &params,
                             const MaterialTextureRefs &textures) noexcept {
  writer.begin_object();
  writer.write_uint("version", kMaterialDocumentVersion);
  write_material_fields(&writer, params, material_field::kAll);
  bool hasAnyTexture = false;
#define ENGINE_MATERIAL_HAS_REF(name, slot, handle, key)                       \
  hasAnyTexture = hasAnyTexture || core::asset_ref_is_valid(textures.slot);
  ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_HAS_REF)
#undef ENGINE_MATERIAL_HAS_REF
  if (hasAnyTexture) {
    writer.write_key("textures");
    writer.begin_object();
#define ENGINE_MATERIAL_WRITE_REF(name, slot, handle, key)                     \
  write_texture_ref(writer, key, textures.slot,                                \
                    (textures.secondUvSet & texture_uv::k##name) != 0U);
    ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_WRITE_REF)
#undef ENGINE_MATERIAL_WRITE_REF
    writer.end_object();
  }
  writer.end_object();
}

bool save_material_asset(const content::AssetCatalog *catalog,
                         const char *virtualPath, const Material &params,
                         const MaterialTextureSlots &textureSlots,
                         const MaterialParent &parent,
                         const MaterialParameterValues *parameters) noexcept {
  if ((catalog == nullptr) || (virtualPath == nullptr) ||
      (virtualPath[0] == '\0')) {
    return log_save_error(virtualPath, "invalid arguments");
  }

  core::JsonWriter writer{core::JsonLayout::Lines};
  writer.begin_object();
  writer.write_uint("version", kMaterialDocumentVersion);
  const char *parentVirtualPath = parent.virtualPath;
  const bool hasParent =
      (parentVirtualPath != nullptr) && (parentVirtualPath[0] != '\0');
  // A material without a parent writes every field, so a reader never has
  // to infer a default; one with a parent writes only what it overrides,
  // or its parent could never reach it again.
  const std::uint16_t written =
      hasParent ? parent.overriddenFields : material_field::kAll;
  if (hasParent &&
      !write_catalogued_ref(&writer, catalog, "parent",
                            content::asset_id_for_path(catalog, parentVirtualPath),
                            virtualPath)) {
    return false;
  }

  write_material_fields(&writer, params, written);
  if (!write_program(&writer, catalog, params, written, hasParent,
                     virtualPath) ||
      !write_texture_slots(&writer, catalog, textureSlots, written, hasParent,
                           virtualPath) ||
      !write_parameters(&writer, catalog, parameters, virtualPath)) {
    return false;
  }
  carry_unknown_material_members(virtualPath, &writer, parameters != nullptr);

  writer.end_object();
  if (!writer.ok()) {
    return log_save_error(virtualPath, "JSON document build failed");
  }

  char osPath[1024] = {};
  if (!core::vfs_resolve_os_path(virtualPath, osPath, sizeof(osPath))) {
    return log_save_error(virtualPath, "virtual path is not mounted");
  }

  if (!core::atomic_write_file(osPath, writer.result(), writer.result_size())) {
    return log_save_error(virtualPath, "staged atomic write failed");
  }

  return true;
}

} // namespace engine::renderer

// Implements the readers of a material document's references and
// parameter values (material_document_reader.h).

#include "material_document_reader.h"

#include <cstddef>
#include <cstdio>
#include <cstring>

#include "engine/content/asset_ref_json.h"
#include "engine/renderer/asset_database.h"

#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/math/vec4.h"

namespace engine::renderer {

namespace {

/// Logs a material document's refusal against its path, as the loader
/// logs its own; always false.
bool refuse(const char *virtualPath, const char *message) noexcept {
  core::log_path_diagnostic(core::LogLevel::Error, "material",
                            (virtualPath != nullptr) ? virtualPath : "<null>",
                            message);
  return false;
}

/// Reads one number or vector value by its shape: a number, or an array
/// of two to four numbers.
bool read_vector_value(const core::JsonParser &parser,
                       const core::JsonValue &value,
                       AuthoredParameter *out) noexcept {
  if (value.type == core::JsonValue::Type::Number) {
    out->kind = AuthoredParameterKind::Float;
    return parser.as_float(value, &out->value.x);
  }
  const std::size_t count = parser.array_size(value);
  float components[4] = {};
  if ((value.type != core::JsonValue::Type::Array) || (count < 2U) ||
      (count > 4U) || !parser.as_float_array(value, components, count)) {
    return false;
  }
  out->kind = static_cast<AuthoredParameterKind>(
      static_cast<std::size_t>(AuthoredParameterKind::Vec2) + (count - 2U));
  out->value =
      math::Vec4(components[0], components[1], components[2], components[3]);
  return true;
}

/// Reads one value by its shape into `out`: a texture reference, which
/// adds the texture to `metadata`'s dependencies, null under a parent, or
/// a number or vector. False, logged, when it is none of those.
bool read_parameter_value(const DocumentReader &reader,
                          const core::JsonValue &value,
                          content::AssetMetadata *metadata,
                          AuthoredParameter *out) noexcept {
  if (value.type == core::JsonValue::Type::String) {
    const content::AssetMetadata *texture = read_catalogued_ref(
        reader, value, content::AssetTypeTag::Texture, out->name.data());
    if (texture == nullptr) {
      return false;
    }
    if (!content::asset_metadata_add_dependency(metadata, texture->assetId)) {
      return refuse(reader.virtualPath, "material dependency table is full");
    }
    out->kind = AuthoredParameterKind::Texture;
    out->texture = texture->assetId;
    return true;
  }
  if (value.type == core::JsonValue::Type::Null) {
    out->kind = AuthoredParameterKind::Cleared;
    if (reader.hasParent) {
      return true;
    }
  } else if (read_vector_value(reader.parser, value, out)) {
    return true;
  }
  return refuse(reader.virtualPath,
                "a parameter is not a number, two to four numbers, a "
                "texture, or null under a parent");
}

/// Where one texture slot reads to: its texture's id and, as bit `uvBit`
/// of `*uvSets`, the UV set it samples.
struct TextureSlotTarget final {
  content::AssetId *texture;
  std::uint8_t *uvSets;
  std::uint8_t uvBit;
};

/// Whether `object` names nothing but "texture" and "uvSet".
bool only_slot_members(const core::JsonParser &parser,
                       const core::JsonValue &object) noexcept {
  for (std::size_t i = 0U; i < parser.object_size(object); ++i) {
    core::JsonValue key{};
    core::JsonValue value{};
    char name[8] = {};
    if (!parser.get_object_member(object, i, &key, &value) ||
        !parser.copy_string_strict(key, name, sizeof(name)) ||
        ((std::strcmp(name, "texture") != 0) &&
         (std::strcmp(name, "uvSet") != 0))) {
      return false;
    }
  }
  return true;
}

/// Reads one texture slot, as read_optional_dependency_ref reads a
/// reference or null, plus the object form for a slot on the mesh's
/// second UV set: {"texture": <reference>, "uvSet": 1}. A reference or
/// null samples the first set, as does an object whose "uvSet" is 0 or
/// absent; any other set, member or value refuses the load.
bool read_optional_texture_slot(const DocumentReader &reader,
                                const core::JsonValue &textures,
                                const char *key,
                                content::AssetMetadata *metadata,
                                const TextureSlotTarget &target) noexcept {
  core::JsonValue field{};
  if (!reader.parser.get_object_field(textures, key, &field)) {
    return true;
  }
  const auto setBit = [&target](bool second) noexcept {
    *target.uvSets =
        static_cast<std::uint8_t>(second ? (*target.uvSets | target.uvBit)
                                         : (*target.uvSets & ~target.uvBit));
  };
  if (field.type != core::JsonValue::Type::Object) {
    setBit(false);
    return read_optional_dependency_ref(reader, textures, key,
                                        content::AssetTypeTag::Texture,
                                        metadata, target.texture);
  }
  core::JsonValue set{};
  std::uint32_t uvSet = 0U;
  if (!only_slot_members(reader.parser, field) ||
      (reader.parser.get_object_field(field, "uvSet", &set) &&
       (!reader.parser.as_uint(set, &uvSet) || (uvSet > 1U)))) {
    return refuse(reader.virtualPath, "a texture slot object names only "
                                      "\"texture\" and \"uvSet\" 0 or 1");
  }
  core::JsonValue texture{};
  if (!reader.parser.get_object_field(field, "texture", &texture) ||
      (texture.type == core::JsonValue::Type::Null)) {
    return refuse(reader.virtualPath, "a texture slot object names no texture");
  }
  setBit(uvSet == 1U);
  return read_optional_dependency_ref(reader, field, "texture",
                                      content::AssetTypeTag::Texture, metadata,
                                      target.texture);
}

} // namespace

const content::AssetMetadata *read_catalogued_ref(const DocumentReader &reader,
                                                  const core::JsonValue &value,
                                                  content::AssetTypeTag type,
                                                  const char *what) noexcept {
  core::AssetRef ref{};
  char message[160] = {};
  if (!content::read_asset_ref(reader.parser, value, &ref)) {
    std::snprintf(message, sizeof(message), "%s is not an asset reference",
                  what);
    static_cast<void>(refuse(reader.virtualPath, message));
    return nullptr;
  }
  const content::AssetMetadata *record =
      content::find_asset_metadata_by_ref(&reader.catalog, ref);
  if (record == nullptr) {
    char refText[content::kAssetRefTextLength + 1U] = {};
    static_cast<void>(content::format_asset_ref(ref, refText, sizeof(refText)));
    std::snprintf(message, sizeof(message), "%s names no catalogued asset: %s",
                  what, refText);
    static_cast<void>(refuse(reader.virtualPath, message));
    return nullptr;
  }
  if (record->typeTag != type) {
    std::snprintf(message, sizeof(message), "%s names an asset of another type",
                  what);
    static_cast<void>(refuse(reader.virtualPath, message));
    return nullptr;
  }
  return record;
}

bool read_material_parameters(const DocumentReader &reader,
                              const core::JsonValue &root,
                              content::AssetMetadata *metadata,
                              MaterialParameterValues *out) noexcept {
  const core::JsonParser &parser = reader.parser;
  const char *virtualPath = reader.virtualPath;
  core::JsonValue object{};
  if (!parser.get_object_field(root, "parameters", &object)) {
    return true;
  }
  if (object.type != core::JsonValue::Type::Object) {
    return refuse(virtualPath, "parameters must be an object");
  }
  const std::size_t count = parser.object_size(object);
  for (std::size_t i = 0U; i < count; ++i) {
    core::JsonValue key{};
    core::JsonValue value{};
    AuthoredParameter parameter{};
    // The value is looked up by its name, which records it as read; a
    // repeated name is refused below before that could pick the first.
    if (!parser.get_object_member(object, i, &key, &value) ||
        !parser.copy_string_strict(key, parameter.name.data(),
                                   parameter.name.size()) ||
        (parameter.name[0] == '\0') ||
        !parser.get_object_field(object, parameter.name.data(), &value)) {
      return refuse(virtualPath, "a parameter name is empty or longer than 31 "
                                 "bytes");
    }
    if (find_authored_parameter(*out, parameter.name.data()) != nullptr) {
      return refuse(virtualPath, "a parameter is named twice");
    }
    if (!read_parameter_value(reader, value, metadata, &parameter)) {
      return false;
    }
    if (!put_authored_parameter(*out, parameter)) {
      return refuse(virtualPath, "more than 16 parameters");
    }
  }
  return true;
}

/// Reads an optional reference to an asset the material depends on -- a
/// texture slot in the "textures" object, or the "program" surface:
/// strict when present, keeps the parent-inherited id when absent
/// (matching every other override field in this schema). A present
/// value is the asset's reference, resolved through the catalog to the
/// id this session knows it by and checked to be of `type`, and recorded
/// as a dependency edge on the owning material's in-progress metadata
/// record.
bool read_optional_dependency_ref(const DocumentReader &reader,
                                  const core::JsonValue &object,
                                  const char *key, content::AssetTypeTag type,
                                  content::AssetMetadata *metadata,
                                  content::AssetId *outId) noexcept {
  core::JsonValue field{};
  if (!reader.parser.get_object_field(object, key, &field)) {
    return true;
  }
  // null clears a reference the parent would otherwise supply. Only a
  // child has anything to clear: in a root material an absent reference
  // is already empty, so null there is not a second spelling of it but a
  // mistake.
  if (field.type == core::JsonValue::Type::Null) {
    if (!reader.hasParent) {
      char message[96] = {};
      std::snprintf(message, sizeof(message),
                    "null %s in a material with no parent", key);
      return refuse(reader.virtualPath, message);
    }
    *outId = content::kInvalidAssetId;
    return true;
  }

  const content::AssetMetadata *dependency =
      read_catalogued_ref(reader, field, type, key);
  if (dependency == nullptr) {
    return false;
  }
  if (!content::asset_metadata_add_dependency(metadata, dependency->assetId)) {
    return refuse(reader.virtualPath, "material dependency table is full");
  }

  *outId = dependency->assetId;
  return true;
}

/// Reads the document's "textures" object, if any, into `slots`, adding
/// each texture to `metadata`'s dependencies.
bool read_texture_refs(const DocumentReader &reader,
                       const core::JsonValue &root,
                       content::AssetMetadata *metadata,
                       MaterialTextureSlots *slots) noexcept {
  core::JsonValue texturesValue{};
  if (!reader.parser.get_object_field(root, "textures", &texturesValue)) {
    return true;
  }
  if (texturesValue.type != core::JsonValue::Type::Object) {
    return refuse(reader.virtualPath, "textures must be an object");
  }
  bool texturesOk = true;
#define ENGINE_MATERIAL_READ_TEXTURE(name, slot, handle, key)                  \
  texturesOk =                                                                 \
      texturesOk && read_optional_texture_slot(                                \
                        reader, texturesValue, key, metadata,                  \
                        TextureSlotTarget{&slots->slot, &slots->secondUvSet,   \
                                          texture_uv::k##name});
  ENGINE_MATERIAL_TEXTURE_FIELDS(ENGINE_MATERIAL_READ_TEXTURE)
#undef ENGINE_MATERIAL_READ_TEXTURE
  return texturesOk;
}

} // namespace engine::renderer

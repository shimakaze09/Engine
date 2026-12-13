// Implements the readers of a material document's references and
// parameter values (material_document_reader.h).

#include "material_document_reader.h"

#include <cstddef>
#include <cstdio>

#include "engine/content/asset_ref_json.h"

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

} // namespace engine::renderer

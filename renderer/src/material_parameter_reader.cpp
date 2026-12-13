// Implements the reader of a material document's "parameters" object
// (material_parameter_reader.h).

#include "material_parameter_reader.h"

#include <cstddef>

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

/// Reads one parameter value by its shape: a number, an array of two to
/// four numbers, or, under a parent, null.
bool read_parameter_value(const core::JsonParser &parser,
                          const core::JsonValue &value, bool hasParent,
                          AuthoredParameter *out) noexcept {
  if (value.type == core::JsonValue::Type::Null) {
    out->kind = AuthoredParameterKind::Cleared;
    return hasParent;
  }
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

} // namespace

bool read_material_parameters(const core::JsonParser &parser,
                              const core::JsonValue &root, bool hasParent,
                              const char *virtualPath,
                              MaterialParameterValues *out) noexcept {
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
    if (value.type == core::JsonValue::Type::String) {
      return refuse(virtualPath, "texture parameters are not read from "
                                 "material documents yet");
    }
    if (!read_parameter_value(parser, value, hasParent, &parameter)) {
      return refuse(virtualPath, "a parameter is not a number, two to four "
                                 "numbers, or null under a parent");
    }
    if (!put_authored_parameter(*out, parameter)) {
      return refuse(virtualPath, "more than 16 parameters");
    }
  }
  return true;
}

} // namespace engine::renderer

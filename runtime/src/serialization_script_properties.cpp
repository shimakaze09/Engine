// Implements the scene and prefab codec of a script's property overrides
// (ScriptPropertiesComponent), declared in serialization_util.h: one object
// per behaviour, each member a property's name and value, the value's JSON
// type its property type. Reads are strict: a malformed value or name
// refuses the component.

#include "serialization_util.h"

#include <cstddef>
#include <cstdio>
#include <cstring>

#include "engine/content/asset_ref_json.h"
#include "engine/core/text_parse.h"
#include "engine/math/script_behaviours.h"

namespace engine::runtime {

namespace {

/// The member an entity reference is written under:
/// {"entity": <persistent id>}.
constexpr const char *kEntityReferenceKey = "entity";
/// The member an asset reference is written under:
/// {"asset": "<guid>#<local id>"}.
constexpr const char *kAssetReferenceKey = "asset";

/// Reads a reference object: {"entity": <persistent id>} or
/// {"asset": "<guid>#<local id>"}, with nothing else in it and naming
/// something.
bool read_reference_object(const core::JsonParser &parser,
                           const core::JsonValue &member,
                           ScriptPropertyValue *value) noexcept {
  core::JsonValue field{};
  if (parser.object_size(member) != 1U) {
    return false;
  }
  if (parser.get_object_field(member, kEntityReferenceKey, &field)) {
    value->type = ScriptPropertyType::Entity;
    return parser.as_uint(field, &value->entity) && (value->entity != 0U);
  }
  value->type = ScriptPropertyType::Asset;
  return parser.get_object_field(member, kAssetReferenceKey, &field) &&
         content::read_asset_ref(parser, field, &value->asset) &&
         core::asset_ref_is_valid(value->asset);
}

/// Spells `value` in its shortest form that reads back as the same float,
/// with a ".0" when it would otherwise read as an integer.
void format_property_float(float value, char *out, std::size_t size) noexcept {
  int written = 0;
  for (int precision = 1; precision <= 9; ++precision) {
    written =
        std::snprintf(out, size, "%.*g", precision, static_cast<double>(value));
    float parsed = 0.0F;
    if ((written > 0) && core::parse_float_token(out, &parsed) &&
        (parsed == value)) {
      break;
    }
  }
  if ((written > 0) && (std::strpbrk(out, ".eE") == nullptr)) {
    std::snprintf(out + written, size - static_cast<std::size_t>(written),
                  ".0");
  }
}

/// Writes behaviour `behaviour`'s overrides as the members of the object
/// the caller opened.
void write_behaviour_property_members(
    core::JsonWriter &writer, const ScriptPropertiesComponent &component,
    std::size_t behaviour) noexcept {
  const std::size_t count =
      (component.count < ScriptPropertiesComponent::kMaxOverrides)
          ? component.count
          : ScriptPropertiesComponent::kMaxOverrides;
  for (std::size_t i = 0U; i < count; ++i) {
    const ScriptPropertiesComponent::Override &entry = component.overrides[i];
    if (entry.behaviour != behaviour) {
      continue;
    }
    switch (entry.value.type) {
    case ScriptPropertyType::Bool:
      writer.write_bool(entry.name, entry.value.boolValue);
      break;
    case ScriptPropertyType::Integer:
      writer.write_int64(entry.name, entry.value.integerValue);
      break;
    case ScriptPropertyType::String:
      writer.write_string(entry.name, entry.value.text);
      break;
    case ScriptPropertyType::Vec3:
      write_vec3(writer, entry.name,
                 math::Vec3(entry.value.vector[0], entry.value.vector[1],
                            entry.value.vector[2]));
      break;
    case ScriptPropertyType::Color:
      write_vec4(writer, entry.name,
                 math::Vec4(entry.value.vector[0], entry.value.vector[1],
                            entry.value.vector[2], entry.value.vector[3]));
      break;
    case ScriptPropertyType::Entity:
      // An object, so the reference reads back as one, not as an integer.
      writer.write_key(entry.name);
      writer.begin_object();
      writer.write_uint(kEntityReferenceKey, entry.value.entity);
      writer.end_object();
      break;
    case ScriptPropertyType::Asset:
      writer.write_key(entry.name);
      writer.begin_object();
      content::write_asset_ref(writer, kAssetReferenceKey, entry.value.asset);
      writer.end_object();
      break;
    case ScriptPropertyType::Float: {
      // A property name is an identifier, so it is its own escaped key.
      char number[48] = {};
      format_property_float(entry.value.floatValue, number, sizeof(number));
      writer.write_raw_member(entry.name, std::strlen(entry.name), number,
                              std::strlen(number));
      break;
    }
    }
  }
}

/// Reads one override's value; its type is its spelling: true or false a
/// bool, a string a string, a number with a '.' or an exponent a float and
/// any other an integer (as Lua reads them), three numbers a vec3 and four
/// a color.
bool read_property_value(const core::JsonParser &parser,
                         const core::JsonValue &member,
                         ScriptPropertyValue *value) noexcept {
  switch (member.type) {
  case core::JsonValue::Type::Bool:
    value->type = ScriptPropertyType::Bool;
    return parser.as_bool(member, &value->boolValue);
  case core::JsonValue::Type::String:
    value->type = ScriptPropertyType::String;
    return parser.copy_string_strict(member, value->text, sizeof(value->text));
  case core::JsonValue::Type::Array: {
    const std::size_t count = parser.array_size(member);
    value->type =
        (count == 3U) ? ScriptPropertyType::Vec3 : ScriptPropertyType::Color;
    return ((count == 3U) || (count == 4U)) &&
           read_float_array(parser, member, value->vector, count);
  }
  case core::JsonValue::Type::Number: {
    bool isFloat = false;
    for (const char *c = member.begin; c < member.end; ++c) {
      isFloat = isFloat || (*c == '.') || (*c == 'e') || (*c == 'E');
    }
    value->type =
        isFloat ? ScriptPropertyType::Float : ScriptPropertyType::Integer;
    return isFloat ? parser.as_float(member, &value->floatValue)
                   : parser.as_int64(member, &value->integerValue);
  }
  case core::JsonValue::Type::Object:
    return read_reference_object(parser, member, value);
  default:
    return false;
  }
}

/// Reads one behaviour's override object into `component`.
bool read_behaviour_property_object(
    const core::JsonParser &parser, const core::JsonValue &object,
    std::size_t behaviour, ScriptPropertiesComponent *component) noexcept {
  if (object.type != core::JsonValue::Type::Object) {
    return false;
  }
  const std::size_t count = parser.object_size(object);
  if (count > ScriptPropertiesComponent::kMaxOverrides) {
    return false;
  }
  for (std::size_t i = 0U; i < count; ++i) {
    core::JsonValue key{};
    core::JsonValue member{};
    char name[kMaxScriptPropertyNameLength + 1U] = {};
    if (!parser.get_object_member(object, i, &key, &member) ||
        !parser.copy_string_strict(key, name, sizeof(name)) ||
        (script_property_override(*component, behaviour, name) != nullptr)) {
      return false;
    }
    ScriptPropertyValue value{};
    if (!read_property_value(parser, member, &value) ||
        !script_properties_set(component, behaviour, name, value)) {
      return false;
    }
    // Read by position, so look it up by name too: only a lookup records
    // a member as read, and a loader names every unrecorded key as one it
    // will lose on the next save.
    core::JsonValue lookedUp{};
    static_cast<void>(parser.get_object_field(object, name, &lookedUp));
  }
  return true;
}

} // namespace

void write_script_properties_component(
    core::JsonWriter &writer, const char *key,
    const ScriptPropertiesComponent &component) noexcept {
  // An empty set writes nothing: an entity whose overrides were all reset
  // saves exactly as one that never had any.
  if (component.count == 0U) {
    return;
  }
  const std::size_t count =
      (component.count < ScriptPropertiesComponent::kMaxOverrides)
          ? component.count
          : ScriptPropertiesComponent::kMaxOverrides;
  std::size_t lastBehaviour = 0U;
  for (std::size_t i = 0U; i < count; ++i) {
    if (component.overrides[i].behaviour > lastBehaviour) {
      lastBehaviour = component.overrides[i].behaviour;
    }
  }
  writer.write_key(key);
  if (lastBehaviour == 0U) {
    writer.begin_object();
    write_behaviour_property_members(writer, component, 0U);
    writer.end_object();
    return;
  }
  writer.begin_array();
  for (std::size_t behaviour = 0U; behaviour <= lastBehaviour; ++behaviour) {
    writer.begin_object();
    write_behaviour_property_members(writer, component, behaviour);
    writer.end_object();
  }
  writer.end_array();
}

bool read_script_properties_component(
    const core::JsonParser &parser, const core::JsonValue &value,
    ScriptPropertiesComponent *outComponent) noexcept {
  if (outComponent == nullptr) {
    return false;
  }
  ScriptPropertiesComponent component{};
  if (value.type == core::JsonValue::Type::Object) {
    if (!read_behaviour_property_object(parser, value, 0U, &component)) {
      return false;
    }
  } else if (value.type == core::JsonValue::Type::Array) {
    const std::size_t count = parser.array_size(value);
    if ((count == 0U) || (count > kMaxScriptBehaviours)) {
      return false;
    }
    for (std::size_t i = 0U; i < count; ++i) {
      core::JsonValue element{};
      if (!parser.get_array_element(value, i, &element) ||
          !read_behaviour_property_object(parser, element, i, &component)) {
        return false;
      }
    }
  } else {
    return false;
  }
  *outComponent = component;
  return true;
}

} // namespace engine::runtime

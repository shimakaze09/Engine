// Implements the scene and prefab codec of the directional-or-point light
// component, declared in serialization_util.h: its colour, direction,
// intensity and type, refusing a type this build does not know, and its
// culling mask when it leaves out a render layer.

#include "serialization_util.h"

#include <cstdint>
#include <cstdio>

#include "engine/core/logging.h"
#include "engine/math/world_component_types.h"
#include "engine/runtime/serialization_keys.h"

namespace engine::runtime {

void write_light_component(core::JsonWriter &writer,
                           const LightComponent &component) noexcept {
  writer.write_key(kJsonKeyLightComponent);
  writer.begin_object();
  write_vec3(writer, "color", component.color);
  write_vec3(writer, "direction", component.direction);
  writer.write_float("intensity", component.intensity);
  writer.write_uint("type", static_cast<std::uint32_t>(component.type));
  write_culling_mask(writer, component.cullingMask);
  writer.end_object();
}

bool read_light_component(const core::JsonParser &parser,
                          const core::JsonValue &lightObject,
                          LightComponent *outComponent) noexcept {
  if ((outComponent == nullptr) ||
      (lightObject.type != core::JsonValue::Type::Object)) {
    return false;
  }

  LightComponent component{};

  core::JsonValue colorValue{};
  if (parser.get_object_field(lightObject, "color", &colorValue)) {
    if (!read_vec3(parser, colorValue, &component.color)) {
      return false;
    }
  }

  core::JsonValue dirValue{};
  if (parser.get_object_field(lightObject, "direction", &dirValue)) {
    if (!read_vec3(parser, dirValue, &component.direction)) {
      return false;
    }
  }

  if (!read_optional_float_strict(parser, lightObject, "intensity",
                                  &component.intensity)) {
    return false;
  }

  core::JsonValue typeValue{};
  std::uint32_t type = static_cast<std::uint32_t>(LightType::Directional);
  if (parser.get_object_field(lightObject, "type", &typeValue)) {
    if (!parser.as_uint(typeValue, &type)) {
      return false;
    }
  }
  // A type this build does not know (a newer build's light, a hand edit)
  // is refused by name: mapping it to Directional would light the level
  // with a sun and write that back as the light's type on the next save.
  if (!math::light_type_known(type)) {
    char message[160] = {};
    static_cast<void>(
        std::snprintf(message, sizeof(message),
                      "Light 'type' %u is not a light type this build knows (0 "
                      "Directional, 1 Point); refusing the load",
                      static_cast<unsigned int>(type)));
    core::log_message(core::LogLevel::Error, "serialization", message);
    return false;
  }
  component.type = static_cast<LightType>(type);
  if (!read_culling_mask(parser, lightObject, &component.cullingMask)) {
    return false;
  }

  *outComponent = component;
  return true;
}

} // namespace engine::runtime

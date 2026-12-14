// Implements the positional asset-reference arrays the scene and prefab
// codecs share (serialization_util.h), and the MaterialSlots component's
// codec, which is one such array. A slot naming nothing is written as the
// empty string, so every slot keeps its index through a round trip.

#include "serialization_util.h"

#include "engine/content/asset_identity.h"
#include "engine/content/asset_ref_json.h"
#include "engine/runtime/serialization_keys.h"

namespace engine::runtime {

namespace {

/// Wire key of the materials of the slots past the first.
constexpr const char *kMaterialSlotsField = "materials";

} // namespace

void write_asset_ref_array(core::JsonWriter &writer, const char *key,
                           const core::AssetRef *refs,
                           std::size_t count) noexcept {
  writer.begin_array(key);
  for (std::size_t i = 0U; i < count; ++i) {
    // Formatting has no failing case on a buffer sized for the longest
    // form, so an empty slot here always means a nil reference and never a
    // dropped one.
    char text[content::kAssetRefTextLength + 1U] = {};
    if (core::asset_ref_is_valid(refs[i])) {
      static_cast<void>(content::format_asset_ref(refs[i], text, sizeof(text)));
    }
    writer.write_string_value(text);
  }
  writer.end_array();
}

bool read_asset_ref_array(const core::JsonParser &parser,
                          const core::JsonValue &value, core::AssetRef *refs,
                          std::size_t capacity) noexcept {
  // More slots than the component holds cannot round-trip: the load is
  // refused whole rather than dropping the authored tail.
  if ((value.type != core::JsonValue::Type::Array) ||
      (parser.array_size(value) > capacity)) {
    return false;
  }
  const std::size_t count = parser.array_size(value);
  for (std::size_t i = 0U; i < count; ++i) {
    core::JsonValue element{};
    char text[content::kAssetRefTextLength + 1U] = {};
    if (!parser.get_array_element(value, i, &element) ||
        !parser.copy_string_strict(element, text, sizeof(text))) {
      return false;
    }
    // An empty slot is an authored "nothing here", which the writer emits
    // for a nil reference; anything else must parse.
    if ((text[0] != '\0') && !content::parse_asset_ref(text, &refs[i])) {
      return false;
    }
  }
  return true;
}

void write_material_slots_component(
    core::JsonWriter &writer,
    const MaterialSlotsComponent &component) noexcept {
  writer.write_key(kJsonKeyMaterialSlotsComponent);
  writer.begin_object();
  write_asset_ref_array(writer, kMaterialSlotsField, component.materialRefs,
                        MaterialSlotsComponent::kSlots);
  writer.end_object();
}

bool read_material_slots_component(
    const core::JsonParser &parser, const core::JsonValue &value,
    MaterialSlotsComponent *outComponent) noexcept {
  if ((outComponent == nullptr) ||
      (value.type != core::JsonValue::Type::Object)) {
    return false;
  }
  MaterialSlotsComponent component{};
  core::JsonValue materials{};
  if (parser.get_object_field(value, kMaterialSlotsField, &materials) &&
      !read_asset_ref_array(parser, materials, component.materialRefs,
                            MaterialSlotsComponent::kSlots)) {
    return false;
  }
  *outComponent = component;
  return true;
}

} // namespace engine::runtime

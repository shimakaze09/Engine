// Implements the decal component's scene and prefab codec declared in
// serialization_util.h: its reflected box and sort order, its material as
// an AssetRef, and its receiver layers when they leave one out.

#include "serialization_util.h"

#include "engine/content/asset_ref_json.h"
#include "engine/math/world_component_types.h"
#include "engine/runtime/decal.h"
#include "engine/runtime/serialization_keys.h"

namespace engine::runtime {

namespace {

/// Wire keys of the decal's material reference and receiver layers.
constexpr const char *kMaterialField = "material";
constexpr const char *kLayersField = "layers";

} // namespace

bool write_decal_component(core::JsonWriter &writer,
                           const ReflectedComponentDescriptors &descs,
                           const DecalComponent &component) noexcept {
  writer.write_key(kJsonKeyDecalComponent);
  writer.begin_object();
  if (!write_reflected_fields(writer, component_descriptor(descs, &component),
                              &component)) {
    return false;
  }
  content::write_asset_ref(writer, kMaterialField, component.materialRef);
  if (component.layers != math::kRenderLayersAll) {
    writer.write_uint(kLayersField, component.layers);
  }
  writer.end_object();
  return !writer.failed();
}

bool read_decal_component(const core::JsonParser &parser,
                          const core::JsonValue &value,
                          const ReflectedComponentDescriptors &descs,
                          DecalComponent *outComponent) noexcept {
  if ((outComponent == nullptr) ||
      (value.type != core::JsonValue::Type::Object)) {
    return false;
  }
  DecalComponent component{};
  if (!read_reflected_component(
          parser, value, component_descriptor(descs, &component), &component)) {
    return false;
  }
  core::JsonValue field{};
  if (parser.get_object_field(value, kMaterialField, &field) &&
      !content::read_asset_ref(parser, field, &component.materialRef)) {
    return false;
  }
  if (parser.get_object_field(value, kLayersField, &field) &&
      !parser.as_uint(field, &component.layers)) {
    return false;
  }
  if (!decal_is_valid(component)) {
    return false;
  }
  *outComponent = component;
  return true;
}

} // namespace engine::runtime

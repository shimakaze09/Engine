// Implements the Mesh Scatter component's scene and prefab codec declared
// in serialization_util.h: its reflected settings, its mesh and material
// as AssetRefs, and its render layers when they are not the default.

#include "serialization_util.h"

#include "engine/content/asset_ref_json.h"
#include "engine/math/world_component_types.h"
#include "engine/runtime/mesh_scatter.h"
#include "engine/runtime/serialization_keys.h"

namespace engine::runtime {

namespace {

/// Wire keys of the scatter's references and render layers.
constexpr const char *kMeshField = "mesh";
constexpr const char *kMaterialField = "material";
constexpr const char *kLayersField = "layers";

/// Reads the reference under `key` when present; false when it is present
/// and not an asset reference.
bool read_optional_ref(const core::JsonParser &parser,
                       const core::JsonValue &object, const char *key,
                       core::AssetRef *out) noexcept {
  core::JsonValue field{};
  return !parser.get_object_field(object, key, &field) ||
         content::read_asset_ref(parser, field, out);
}

} // namespace

bool write_mesh_scatter_component(
    core::JsonWriter &writer, const ReflectedComponentDescriptors &descs,
    const MeshScatterComponent &component) noexcept {
  writer.write_key(kJsonKeyMeshScatterComponent);
  writer.begin_object();
  if (!write_reflected_fields(writer, component_descriptor(descs, &component),
                              &component)) {
    return false;
  }
  content::write_asset_ref(writer, kMeshField, component.meshRef);
  content::write_asset_ref(writer, kMaterialField, component.materialRef);
  if (component.layers != math::kRenderLayerDefault) {
    writer.write_uint(kLayersField, component.layers);
  }
  writer.end_object();
  return !writer.failed();
}

bool read_mesh_scatter_component(const core::JsonParser &parser,
                                 const core::JsonValue &value,
                                 const ReflectedComponentDescriptors &descs,
                                 MeshScatterComponent *outComponent) noexcept {
  if ((outComponent == nullptr) ||
      (value.type != core::JsonValue::Type::Object)) {
    return false;
  }
  MeshScatterComponent component{};
  core::JsonValue layers{};
  if (!read_reflected_component(
          parser, value, component_descriptor(descs, &component), &component) ||
      !read_optional_ref(parser, value, kMeshField, &component.meshRef) ||
      !read_optional_ref(parser, value, kMaterialField,
                         &component.materialRef) ||
      (parser.get_object_field(value, kLayersField, &layers) &&
       !parser.as_uint(layers, &component.layers)) ||
      !mesh_scatter_is_valid(component)) {
    return false;
  }
  *outComponent = component;
  return true;
}

} // namespace engine::runtime

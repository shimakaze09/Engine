// Implements the Mesh component's scene and prefab codec declared in
// serialization_util.h: its mesh and material references, the inline
// material it falls back to, and the capture source, render layers and
// shadow casting and receiving it carries. Each optional field is written only
// when it differs from the component's default, so a mesh that sets none keeps
// the form older files have.

#include "serialization_util.h"

#include "engine/content/asset_ref_json.h"
#include "engine/runtime/serialization_keys.h"

namespace engine::runtime {

namespace {

constexpr const char *kCaptureSourceField = "sceneCaptureSourceId";
constexpr const char *kLayersField = "layers";
constexpr const char *kCastShadowsField = "castShadows";
constexpr const char *kReceiveShadowsField = "receiveShadows";

bool read_mesh_references(const core::JsonParser &parser,
                          const core::JsonValue &meshObject,
                          MeshComponent *component) noexcept {
  core::JsonValue refValue{};
  if (parser.get_object_field(meshObject, kMeshRefField, &refValue) &&
      !content::read_asset_ref(parser, refValue, &component->meshRef)) {
    return false;
  }
  return !parser.get_object_field(meshObject, kMaterialRefField, &refValue) ||
         content::read_asset_ref(parser, refValue, &component->materialRef);
}

bool read_inline_material(const core::JsonParser &parser,
                          const core::JsonValue &meshObject,
                          MeshComponent *component) noexcept {
  core::JsonValue albedoValue{};
  if (parser.get_object_field(meshObject, "albedo", &albedoValue) &&
      !read_vec3(parser, albedoValue, &component->albedo)) {
    return false;
  }
  return read_optional_float_strict(parser, meshObject, "roughness",
                                    &component->roughness) &&
         read_optional_float_strict(parser, meshObject, "metallic",
                                    &component->metallic) &&
         read_optional_float_strict(parser, meshObject, "opacity",
                                    &component->opacity);
}

/// The capture source, render layers and shadow casting and receiving:
/// each absent takes the default, and each present with the wrong type
/// fails the read.
bool read_mesh_options(const core::JsonParser &parser,
                       const core::JsonValue &meshObject,
                       MeshComponent *component) noexcept {
  core::JsonValue value{};
  if (parser.get_object_field(meshObject, kCaptureSourceField, &value) &&
      !parser.as_uint(value, &component->sceneCaptureSourceId)) {
    return false;
  }
  if (parser.get_object_field(meshObject, kLayersField, &value) &&
      !parser.as_uint(value, &component->layers)) {
    return false;
  }
  if (parser.get_object_field(meshObject, kCastShadowsField, &value) &&
      !parser.as_bool(value, &component->castShadows)) {
    return false;
  }
  return !parser.get_object_field(meshObject, kReceiveShadowsField, &value) ||
         parser.as_bool(value, &component->receiveShadows);
}

} // namespace

void write_mesh_component(core::JsonWriter &writer,
                          const MeshComponent &component) noexcept {
  writer.write_key(kJsonKeyMeshComponent);
  writer.begin_object();
  content::write_asset_ref(writer, kMeshRefField, component.meshRef);
  content::write_asset_ref(writer, kMaterialRefField, component.materialRef);
  write_vec3(writer, "albedo", component.albedo);
  writer.write_float("roughness", component.roughness);
  writer.write_float("metallic", component.metallic);
  writer.write_float("opacity", component.opacity);
  if (component.sceneCaptureSourceId != 0U) {
    writer.write_uint(kCaptureSourceField, component.sceneCaptureSourceId);
  }
  if (component.layers != math::kRenderLayerDefault) {
    writer.write_uint(kLayersField, component.layers);
  }
  if (!component.castShadows) {
    writer.write_bool(kCastShadowsField, false);
  }
  if (!component.receiveShadows) {
    writer.write_bool(kReceiveShadowsField, false);
  }
  writer.end_object();
}

bool read_mesh_component(const core::JsonParser &parser,
                         const core::JsonValue &meshObject,
                         MeshComponent *outComponent) noexcept {
  if ((outComponent == nullptr) ||
      (meshObject.type != core::JsonValue::Type::Object)) {
    return false;
  }
  MeshComponent component{};
  if (!read_mesh_references(parser, meshObject, &component) ||
      !read_inline_material(parser, meshObject, &component) ||
      !read_mesh_options(parser, meshObject, &component)) {
    return false;
  }
  *outComponent = component;
  return true;
}

} // namespace engine::runtime

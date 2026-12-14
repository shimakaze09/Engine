// Implements the Camera component's scene and prefab codec declared in
// serialization_util.h: its reflected lens and priority fields, then its
// culling and overlay masks and its Post Profile as an AssetRef, each
// written only when it differs from the default so a camera that sets none
// keeps the form the reflected writer alone gave it.

#include "serialization_util.h"

#include "engine/content/asset_ref_json.h"
#include "engine/runtime/serialization_keys.h"

namespace engine::runtime {

namespace {

/// Wire key of the camera's Post Profile reference.
constexpr const char *kPostProfileField = "postProfile";
/// Wire key of the camera's culling mask.
constexpr const char *kCullingMaskField = "cullingMask";
/// Wire key of the camera's overlay mask.
constexpr const char *kOverlayMaskField = "overlayMask";

} // namespace

bool write_camera_component(core::JsonWriter &writer,
                            const ReflectedComponentDescriptors &descs,
                            const CameraComponent &component) noexcept {
  writer.write_key(kJsonKeyCameraComponent);
  writer.begin_object();
  if (!write_reflected_fields(writer, component_descriptor(descs, &component),
                              &component)) {
    return false;
  }
  if (component.cullingMask != math::kRenderLayersAll) {
    writer.write_uint(kCullingMaskField, component.cullingMask);
  }
  if (component.overlayMask != 0U) {
    writer.write_uint(kOverlayMaskField, component.overlayMask);
  }
  content::write_asset_ref(writer, kPostProfileField,
                           component.postProfileRef);
  writer.end_object();
  return !writer.failed();
}

bool read_camera_component(const core::JsonParser &parser,
                           const core::JsonValue &value,
                           const ReflectedComponentDescriptors &descs,
                           CameraComponent *outComponent) noexcept {
  if ((outComponent == nullptr) ||
      (value.type != core::JsonValue::Type::Object)) {
    return false;
  }
  CameraComponent component{};
  if (!read_reflected_component(parser, value,
                                component_descriptor(descs, &component),
                                &component)) {
    return false;
  }
  core::JsonValue maskValue{};
  if (parser.get_object_field(value, kCullingMaskField, &maskValue) &&
      !parser.as_uint(maskValue, &component.cullingMask)) {
    return false;
  }
  if (parser.get_object_field(value, kOverlayMaskField, &maskValue) &&
      !parser.as_uint(maskValue, &component.overlayMask)) {
    return false;
  }
  core::JsonValue refValue{};
  if (parser.get_object_field(value, kPostProfileField, &refValue) &&
      !content::read_asset_ref(parser, refValue, &component.postProfileRef)) {
    return false;
  }
  *outComponent = component;
  return true;
}

} // namespace engine::runtime

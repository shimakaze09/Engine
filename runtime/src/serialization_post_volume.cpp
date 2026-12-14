// Implements the Post Volume component's scene and prefab codec declared
// in serialization_util.h: its reflected box, priority and blend, then its
// Post Profile as an AssetRef.

#include "serialization_util.h"

#include "engine/content/asset_ref_json.h"
#include "engine/runtime/post_volume.h"
#include "engine/runtime/serialization_keys.h"

namespace engine::runtime {

namespace {

/// Wire key of the volume's Post Profile reference.
constexpr const char *kProfileField = "profile";

} // namespace

bool write_post_volume_component(
    core::JsonWriter &writer, const ReflectedComponentDescriptors &descs,
    const PostVolumeComponent &component) noexcept {
  writer.write_key(kJsonKeyPostVolumeComponent);
  writer.begin_object();
  if (!write_reflected_fields(writer, component_descriptor(descs, &component),
                              &component)) {
    return false;
  }
  content::write_asset_ref(writer, kProfileField, component.profileRef);
  writer.end_object();
  return !writer.failed();
}

bool read_post_volume_component(const core::JsonParser &parser,
                                const core::JsonValue &value,
                                const ReflectedComponentDescriptors &descs,
                                PostVolumeComponent *outComponent) noexcept {
  if ((outComponent == nullptr) ||
      (value.type != core::JsonValue::Type::Object)) {
    return false;
  }
  PostVolumeComponent component{};
  if (!read_reflected_component(
          parser, value, component_descriptor(descs, &component), &component)) {
    return false;
  }
  core::JsonValue refValue{};
  if (parser.get_object_field(value, kProfileField, &refValue) &&
      !content::read_asset_ref(parser, refValue, &component.profileRef)) {
    return false;
  }
  if (!post_volume_is_valid(component)) {
    return false;
  }
  *outComponent = component;
  return true;
}

} // namespace engine::runtime

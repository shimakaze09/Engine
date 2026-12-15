// Implements the scene and prefab codec of a render-layer culling mask,
// declared in serialization_util.h: the mask alone, which the light codec
// writes, and the components whose other fields are all reflected (the
// reflection probe, the scene capture, the point and spot lights), which
// write those fields and then the mask. The mask is written only when it
// leaves out a render layer.

#include "serialization_util.h"

#include "engine/math/world_component_types.h"

namespace engine::runtime {

namespace {

/// Wire key of a culling mask.
constexpr const char *kCullingMaskField = "cullingMask";

} // namespace

void write_culling_mask(core::JsonWriter &writer,
                        std::uint32_t cullingMask) noexcept {
  if (cullingMask != math::kRenderLayersAll) {
    writer.write_uint(kCullingMaskField, cullingMask);
  }
}

bool read_culling_mask(const core::JsonParser &parser,
                       const core::JsonValue &object,
                       std::uint32_t *cullingMask) noexcept {
  if (cullingMask == nullptr) {
    return false;
  }
  std::uint32_t mask = math::kRenderLayersAll;
  core::JsonValue maskValue{};
  if (parser.get_object_field(object, kCullingMaskField, &maskValue) &&
      !parser.as_uint(maskValue, &mask)) {
    return false;
  }
  *cullingMask = mask;
  return true;
}

bool write_culling_mask_component(core::JsonWriter &writer, const char *key,
                                  const core::TypeDescriptor &descriptor,
                                  const void *instance,
                                  std::uint32_t cullingMask) noexcept {
  writer.write_key(key);
  writer.begin_object();
  if (!write_reflected_fields(writer, descriptor, instance)) {
    return false;
  }
  write_culling_mask(writer, cullingMask);
  writer.end_object();
  return !writer.failed();
}

bool read_culling_mask_component(const core::JsonParser &parser,
                                 const core::JsonValue &value,
                                 const core::TypeDescriptor &descriptor,
                                 void *instance,
                                 std::uint32_t *cullingMask) noexcept {
  return (cullingMask != nullptr) &&
         (value.type == core::JsonValue::Type::Object) &&
         read_reflected_component(parser, value, descriptor, instance) &&
         read_culling_mask(parser, value, cullingMask);
}

} // namespace engine::runtime

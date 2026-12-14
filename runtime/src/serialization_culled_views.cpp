// Implements the scene and prefab codec the offscreen views share, the
// reflection probe and the scene capture, declared in serialization_util.h:
// their reflected fields, then their culling mask only when it leaves out
// a render layer.

#include "serialization_util.h"

#include "engine/math/world_component_types.h"

namespace engine::runtime {

namespace {

/// Wire key of an offscreen view's culling mask.
constexpr const char *kCullingMaskField = "cullingMask";

} // namespace

bool write_culled_view_component(core::JsonWriter &writer, const char *key,
                                 const core::TypeDescriptor &descriptor,
                                 const void *instance,
                                 std::uint32_t cullingMask) noexcept {
  writer.write_key(key);
  writer.begin_object();
  if (!write_reflected_fields(writer, descriptor, instance)) {
    return false;
  }
  if (cullingMask != math::kRenderLayersAll) {
    writer.write_uint(kCullingMaskField, cullingMask);
  }
  writer.end_object();
  return !writer.failed();
}

bool read_culled_view_component(const core::JsonParser &parser,
                                const core::JsonValue &value,
                                const core::TypeDescriptor &descriptor,
                                void *instance,
                                std::uint32_t *cullingMask) noexcept {
  if ((cullingMask == nullptr) ||
      (value.type != core::JsonValue::Type::Object) ||
      !read_reflected_component(parser, value, descriptor, instance)) {
    return false;
  }
  std::uint32_t mask = math::kRenderLayersAll;
  core::JsonValue maskValue{};
  if (parser.get_object_field(value, kCullingMaskField, &maskValue) &&
      !parser.as_uint(maskValue, &mask)) {
    return false;
  }
  *cullingMask = mask;
  return true;
}

} // namespace engine::runtime

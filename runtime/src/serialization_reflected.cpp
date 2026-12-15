// Implements the reflection-driven component codec declared in
// serialization_util.h: a component's fields written and read one per
// field descriptor registered in reflect_types.cpp, for the scene and the
// prefab serializer alike. A component whose fields reflection cannot
// describe (64-bit asset ids, enums that must be checked, arrays, bounded
// strings) has a hand-written codec instead, which may still write its
// reflected fields through write_reflected_fields beside its own.

#include "serialization_util.h"

#include <cstdint>
#include <cstring>
#include <limits>

namespace engine::runtime {

namespace {

// True when every byte of the field is zero: the value an optional field
// is omitted at and read back as. A field lying outside the type is not
// zero, so the write below reaches its own refusal.
bool field_bytes_are_zero(const core::TypeDescriptor &descriptor,
                          const core::TypeField &field,
                          const void *instance) noexcept {
  if ((field.offset > descriptor.size) ||
      (field.size > (descriptor.size - field.offset))) {
    return false;
  }
  const auto *bytes =
      static_cast<const unsigned char *>(instance) + field.offset;
  for (std::size_t i = 0U; i < field.size; ++i) {
    if (bytes[i] != 0U) {
      return false;
    }
  }
  return true;
}

/// Writes the `T` behind `field` through `write`; false when the field
/// does not resolve to a `T`.
template <typename T, typename Write>
bool write_field_as(const core::TypeDescriptor &descriptor,
                    const core::TypeField &field, const void *instance,
                    Write write) noexcept {
  const T *value = descriptor.field_ptr<T>(instance, field);
  if (value == nullptr) {
    return false;
  }
  write(*value);
  return true;
}

/// Writes one reflected field under its wire key.
bool write_reflected_field(core::JsonWriter &writer,
                           const core::TypeDescriptor &descriptor,
                           const core::TypeField &field,
                           const void *instance) noexcept {
  const char *key = field.key;
  switch (field.kind) {
  case core::TypeField::Kind::Float:
    return write_field_as<float>(descriptor, field, instance,
                                 [&](float v) { writer.write_float(key, v); });
  case core::TypeField::Kind::Int32:
    return write_field_as<std::int32_t>(
        descriptor, field, instance,
        [&](std::int32_t v) { writer.write_int64(key, v); });
  case core::TypeField::Kind::Uint32:
    return write_field_as<std::uint32_t>(
        descriptor, field, instance,
        [&](std::uint32_t v) { writer.write_uint(key, v); });
  case core::TypeField::Kind::Bool:
    return write_field_as<bool>(descriptor, field, instance,
                                [&](bool v) { writer.write_bool(key, v); });
  case core::TypeField::Kind::Vec2:
    return write_field_as<math::Vec2>(
        descriptor, field, instance,
        [&](const math::Vec2 &v) { write_vec2(writer, key, v); });
  case core::TypeField::Kind::Vec3:
    return write_field_as<math::Vec3>(
        descriptor, field, instance,
        [&](const math::Vec3 &v) { write_vec3(writer, key, v); });
  case core::TypeField::Kind::Vec4:
    return write_field_as<math::Vec4>(
        descriptor, field, instance,
        [&](const math::Vec4 &v) { write_vec4(writer, key, v); });
  case core::TypeField::Kind::Quat:
    return write_field_as<math::Quat>(
        descriptor, field, instance,
        [&](const math::Quat &v) { write_quat(writer, key, v); });
  }
  return false;
}

/// Reads `value` into the `T` behind `field` through `read`, which returns
/// whether `value` held a `T`; false when it did not or the field does not
/// resolve to a `T`.
template <typename T, typename Read>
bool read_field_as(const core::TypeDescriptor &descriptor,
                   const core::TypeField &field, void *instance,
                   Read read) noexcept {
  T *out = descriptor.field_ptr<T>(instance, field);
  return (out != nullptr) && read(out);
}

/// A signed 32-bit integer; a value outside the type is malformed, never
/// clamped.
bool read_int32(const core::JsonParser &parser, const core::JsonValue &value,
                std::int32_t *out) noexcept {
  std::int64_t wide = 0;
  if (!parser.as_int64(value, &wide) ||
      (wide < std::numeric_limits<std::int32_t>::min()) ||
      (wide > std::numeric_limits<std::int32_t>::max())) {
    return false;
  }
  *out = static_cast<std::int32_t>(wide);
  return true;
}

/// Reads one present reflected field; false when its value is malformed.
bool read_reflected_field(const core::JsonParser &parser,
                          const core::JsonValue &value,
                          const core::TypeDescriptor &descriptor,
                          const core::TypeField &field,
                          void *instance) noexcept {
  const core::TypeDescriptor &d = descriptor;
  switch (field.kind) {
  case core::TypeField::Kind::Float:
    return read_field_as<float>(d, field, instance, [&](float *out) {
      return parser.as_float(value, out);
    });
  case core::TypeField::Kind::Int32:
    return read_field_as<std::int32_t>(
        d, field, instance,
        [&](std::int32_t *out) { return read_int32(parser, value, out); });
  case core::TypeField::Kind::Uint32:
    return read_field_as<std::uint32_t>(
        d, field, instance,
        [&](std::uint32_t *out) { return parser.as_uint(value, out); });
  case core::TypeField::Kind::Bool:
    return read_field_as<bool>(d, field, instance, [&](bool *out) {
      return parser.as_bool(value, out);
    });
  case core::TypeField::Kind::Vec2:
    return read_field_as<math::Vec2>(d, field, instance, [&](math::Vec2 *out) {
      return read_vec2(parser, value, out);
    });
  case core::TypeField::Kind::Vec3:
    return read_field_as<math::Vec3>(d, field, instance, [&](math::Vec3 *out) {
      return read_vec3(parser, value, out);
    });
  case core::TypeField::Kind::Vec4:
    return read_field_as<math::Vec4>(d, field, instance, [&](math::Vec4 *out) {
      return read_vec4(parser, value, out);
    });
  case core::TypeField::Kind::Quat:
    return read_field_as<math::Quat>(d, field, instance, [&](math::Quat *out) {
      return read_quat(parser, value, out);
    });
  }
  return false;
}

/// Gives an absent field the value its absence means: zero for an
/// optional field, which is written only while nonzero, whatever the
/// instance held, and the caller's default for any other. False when the
/// field lies outside the type.
bool read_absent_field(const core::TypeDescriptor &descriptor,
                       const core::TypeField &field, void *instance) noexcept {
  if (!field.omitWhenZero) {
    return true;
  }
  if ((field.offset > descriptor.size) ||
      (field.size > (descriptor.size - field.offset))) {
    return false;
  }
  std::memset(static_cast<unsigned char *>(instance) + field.offset, 0,
              field.size);
  return true;
}

} // namespace

bool write_reflected_fields(core::JsonWriter &writer,
                            const core::TypeDescriptor &descriptor,
                            const void *instance) noexcept {
  if (instance == nullptr) {
    return false;
  }
  for (std::size_t i = 0U; i < descriptor.fieldCount; ++i) {
    const core::TypeField &field = descriptor.fields[i];
    const bool omitted = (field.key == nullptr) ||
                         (field.omitWhenZero &&
                          field_bytes_are_zero(descriptor, field, instance));
    if (!omitted &&
        (!write_reflected_field(writer, descriptor, field, instance) ||
         writer.failed())) {
      return false;
    }
  }
  return !writer.failed();
}

bool write_reflected_component(core::JsonWriter &writer,
                               const char *componentName,
                               const core::TypeDescriptor &descriptor,
                               const void *instance) noexcept {
  if ((componentName == nullptr) || (instance == nullptr)) {
    return false;
  }
  writer.write_key(componentName);
  writer.begin_object();
  if (!write_reflected_fields(writer, descriptor, instance)) {
    return false;
  }
  writer.end_object();
  return !writer.failed();
}

bool read_reflected_component(const core::JsonParser &parser,
                              const core::JsonValue &componentObject,
                              const core::TypeDescriptor &descriptor,
                              void *instance) noexcept {
  if ((instance == nullptr) ||
      (componentObject.type != core::JsonValue::Type::Object)) {
    return false;
  }
  for (std::size_t i = 0U; i < descriptor.fieldCount; ++i) {
    const core::TypeField &field = descriptor.fields[i];
    if (field.key == nullptr) {
      continue;
    }
    core::JsonValue fieldValue{};
    const bool read =
        parser.get_object_field(componentObject, field.key, &fieldValue)
            ? read_reflected_field(parser, fieldValue, descriptor, field,
                                   instance)
            : read_absent_field(descriptor, field, instance);
    if (!read) {
      return false;
    }
  }
  return true;
}

} // namespace engine::runtime

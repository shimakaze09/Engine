// Implements the by-name material parameter values a material document
// authors (material_parameter_values.h).

#include "engine/renderer/material_parameter_values.h"

#include <cstring>

namespace engine::renderer {

namespace {

/// The index of the entry named `name` in `values`, or count when none.
std::size_t index_of(const MaterialParameterValues &values,
                     const char *name) noexcept {
  for (std::size_t i = 0U; i < values.count; ++i) {
    if (std::strncmp(values.entries[i].name.data(), name,
                     kProgramParameterNameCapacity) == 0) {
      return i;
    }
  }
  return values.count;
}

/// Removes entry `index`, keeping the others in order.
void erase_entry(MaterialParameterValues &values, std::size_t index) noexcept {
  for (std::size_t i = index + 1U; i < values.count; ++i) {
    values.entries[i - 1U] = values.entries[i];
  }
  --values.count;
  values.entries[values.count] = AuthoredParameter{};
}

} // namespace

const AuthoredParameter *
find_authored_parameter(const MaterialParameterValues &values,
                        const char *name) noexcept {
  if (name == nullptr) {
    return nullptr;
  }
  const std::size_t index = index_of(values, name);
  return (index < values.count) ? &values.entries[index] : nullptr;
}

bool put_authored_parameter(MaterialParameterValues &values,
                            const AuthoredParameter &parameter) noexcept {
  const std::size_t index = index_of(values, parameter.name.data());
  if (index < values.count) {
    values.entries[index] = parameter;
    return true;
  }
  if (values.count == values.entries.size()) {
    return false;
  }
  values.entries[values.count] = parameter;
  ++values.count;
  return true;
}

bool remove_authored_parameter(MaterialParameterValues &values,
                               const char *name) noexcept {
  const std::size_t index =
      (name != nullptr) ? index_of(values, name) : values.count;
  if (index == values.count) {
    return false;
  }
  erase_entry(values, index);
  return true;
}

bool apply_authored_parameters(MaterialParameterValues &inherited,
                               const MaterialParameterValues &own) noexcept {
  MaterialParameterValues merged = inherited;
  for (std::size_t i = 0U; i < own.count; ++i) {
    const AuthoredParameter &value = own.entries[i];
    if (value.kind != AuthoredParameterKind::Cleared) {
      if (!put_authored_parameter(merged, value)) {
        return false;
      }
      continue;
    }
    const std::size_t index = index_of(merged, value.name.data());
    if (index < merged.count) {
      erase_entry(merged, index);
    }
  }
  inherited = merged;
  return true;
}

AuthoredParameter default_authored_parameter(
    const ProgramParameterDeclaration &declared) noexcept {
  AuthoredParameter value{};
  value.name = declared.name;
  value.kind = authored_parameter_kind(declared.type);
  if (value.kind != AuthoredParameterKind::Texture) {
    value.value = declared.defaultValue;
  }
  return value;
}

bool same_authored_parameters(const MaterialParameterValues &a,
                              const MaterialParameterValues &b) noexcept {
  if (a.count != b.count) {
    return false;
  }
  for (std::size_t i = 0U; i < a.count; ++i) {
    const AuthoredParameter &x = a.entries[i];
    const AuthoredParameter &y = b.entries[i];
    if ((std::strncmp(x.name.data(), y.name.data(),
                      kProgramParameterNameCapacity) != 0) ||
        (x.kind != y.kind) || (x.texture != y.texture) ||
        (x.value.x != y.value.x) || (x.value.y != y.value.y) ||
        (x.value.z != y.value.z) || (x.value.w != y.value.w)) {
      return false;
    }
  }
  return true;
}

} // namespace engine::renderer

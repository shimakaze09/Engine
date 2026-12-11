// Declares how a test addresses a component through the scripting
// bridge: the bridge numbers every persistent component type by registry
// row, and these find a type's row by the name REFLECT_TYPE gave it and
// write or remove it there, as the scripting queue does.

#pragma once

#include <cstddef>
#include <cstring>

#include "engine/core/reflect.h"
#include "engine/scripting/runtime_services.h"

namespace engine::tests {

/// No row: the bridge does not number a type of that name.
inline constexpr std::size_t kNoComponentRow = static_cast<std::size_t>(-1);

/// The row of the type named `reflectedName`, or kNoComponentRow.
inline std::size_t component_row(const scripting::RuntimeServices *services,
                                  const char *reflectedName) noexcept {
  if ((services == nullptr) || (services->component_type_count == nullptr) ||
      (services->component_type_at == nullptr)) {
    return kNoComponentRow;
  }
  for (std::size_t i = 0U; i < services->component_type_count(); ++i) {
    const char *sceneKey = nullptr;
    const core::TypeDescriptor *descriptor = nullptr;
    if (services->component_type_at(i, &sceneKey, &descriptor) &&
        (descriptor != nullptr) &&
        (std::strcmp(descriptor->name, reflectedName) == 0)) {
      return i;
    }
  }
  return kNoComponentRow;
}

/// The bridge's write_component for `value`, a component of the type
/// named `reflectedName`.
template <typename T>
bool write_component_row(const scripting::RuntimeServices *services,
                         runtime::World *world, core::Entity entity,
                         const char *reflectedName, const T &value) noexcept {
  return services->write_component(
      world, entity, component_row(services, reflectedName), &value);
}

/// The bridge's remove_component for the type named `reflectedName`.
inline bool remove_component_row(const scripting::RuntimeServices *services,
                                 runtime::World *world, core::Entity entity,
                                 const char *reflectedName) noexcept {
  return services->remove_component(world, entity,
                                    component_row(services, reflectedName));
}

/// The bridge's read_component into `out`, a component of the type named
/// `reflectedName`.
template <typename T>
bool read_component_row(const scripting::RuntimeServices *services,
                        runtime::World *world, core::Entity entity,
                        const char *reflectedName, T *out) noexcept {
  return services->read_component(world, entity,
                                  component_row(services, reflectedName), out,
                                  sizeof(T));
}

} // namespace engine::tests

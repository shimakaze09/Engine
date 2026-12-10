// Implements the component-view half of the scripting bridge declared in
// scripting_bridge_components.h, expanded from the component registry.

#include "scripting_bridge_components.h"

#include <cstring>

#include "component_registry.h"
#include "engine/core/reflect.h"
#include "engine/runtime/reflect_types.h"

namespace engine::runtime {

namespace {

/// What one registry row offers a view.
struct ViewRow final {
  const char *sceneKey;
  /// The name REFLECT_TYPE registered the type under.
  const char *reflectedName;
  std::size_t size;
  bool (*read)(const World &world, Entity entity, void *out) noexcept;
};

template <typename T, bool (World::*Get)(Entity, T *) const noexcept>
bool read_row(const World &world, Entity entity, void *out) noexcept {
  return (world.*Get)(entity, static_cast<T *>(out));
}

#define ENGINE_VIEW_ROW(Type, key, getter, adder, remover)                     \
  ViewRow{key, "engine::runtime::" #Type, sizeof(Type),                         \
          &read_row<Type, &World::getter>},
constexpr ViewRow kRows[] = {ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_VIEW_ROW)};
#undef ENGINE_VIEW_ROW

constexpr std::size_t kRowCount = sizeof(kRows) / sizeof(kRows[0]);

std::size_t component_type_count() noexcept { return kRowCount; }

bool component_type_at(std::size_t index, const char **sceneKey,
                       const core::TypeDescriptor **descriptor) noexcept {
  if ((index >= kRowCount) || (sceneKey == nullptr) ||
      (descriptor == nullptr)) {
    return false;
  }
  ensure_runtime_reflection_registered();
  *sceneKey = kRows[index].sceneKey;
  *descriptor =
      core::global_type_registry().find_type(kRows[index].reflectedName);
  return true;
}

bool read_component(World *world, core::Entity entity, std::size_t index,
                    void *out, std::size_t capacity) noexcept {
  return (world != nullptr) && (index < kRowCount) && (out != nullptr) &&
         (capacity >= kRows[index].size) &&
         kRows[index].read(*world, entity, out);
}

} // namespace

void fill_component_view_services(
    scripting::WorldServices *services) noexcept {
  services->component_type_count = &component_type_count;
  services->component_type_at = &component_type_at;
  services->read_component = &read_component;
}

} // namespace engine::runtime

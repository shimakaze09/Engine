// Implements the scripting bridge's generic component access declared in
// scripting_bridge_components.h — every read, write and removal a script
// makes, by registry row — expanded from the component registry.

#include "scripting_bridge_components.h"

#include <array>
#include <cstring>

#include "component_registry.h"
#include "engine/core/reflect.h"
#include "engine/runtime/reflect_types.h"

namespace engine::runtime {

namespace {

/// What one registry row offers a script.
struct ScriptRow final {
  const char *sceneKey;
  /// The name REFLECT_TYPE registered the type under.
  const char *reflectedName;
  std::size_t size;
  bool (*read)(const World &world, Entity entity, void *out) noexcept;
  bool (*write)(World &world, Entity entity, const void *bytes) noexcept;
  bool (*remove)(World &world, Entity entity) noexcept;
};

/// Whether a script may give `entity` this component now. Every type
/// admits it except a spring arm, which places its entity's camera and so
/// needs a Camera there, or it would become one itself.
template <typename T> bool admits(const World &, Entity) noexcept {
  return true;
}
template <>
bool admits<SpringArmComponent>(const World &world, Entity entity) noexcept {
  return world.has_camera_component(entity);
}

template <typename T, bool (World::*Get)(Entity, T *) const noexcept>
bool read_row(const World &world, Entity entity, void *out) noexcept {
  return (world.*Get)(entity, static_cast<T *>(out));
}

template <typename T, auto Add>
bool write_row(World &world, Entity entity, const void *bytes) noexcept {
  T component{};
  std::memcpy(&component, bytes, sizeof(T));
  return admits<T>(world, entity) && (world.*Add)(entity, component);
}

template <auto Remove>
bool remove_row(World &world, Entity entity) noexcept {
  return (world.*Remove)(entity);
}

#define ENGINE_SCRIPT_ROW(Type, key, getter, adder, remover)                   \
  ScriptRow{key,                                                               \
            "engine::runtime::" #Type,                                         \
            sizeof(Type),                                                      \
            &read_row<Type, &World::getter>,                                   \
            &write_row<Type, &World::adder>,                                   \
            &remove_row<&World::remover>},
constexpr ScriptRow kRows[] = {
    ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_SCRIPT_ROW)};
#undef ENGINE_SCRIPT_ROW

constexpr std::size_t kRowCount = sizeof(kRows) / sizeof(kRows[0]);

std::size_t component_type_count() noexcept { return kRowCount; }

/// Each row's descriptor, looked up by name once: every script write asks
/// for its row's, and the registry's lookup is a string search.
const std::array<const core::TypeDescriptor *, kRowCount> &
row_descriptors() noexcept {
  static const std::array<const core::TypeDescriptor *, kRowCount>
      descriptors = [] {
        ensure_runtime_reflection_registered();
        std::array<const core::TypeDescriptor *, kRowCount> found{};
        for (std::size_t i = 0U; i < kRowCount; ++i) {
          found[i] =
              core::global_type_registry().find_type(kRows[i].reflectedName);
        }
        return found;
      }();
  return descriptors;
}

bool component_type_at(std::size_t index, const char **sceneKey,
                       const core::TypeDescriptor **descriptor) noexcept {
  if ((index >= kRowCount) || (sceneKey == nullptr) ||
      (descriptor == nullptr)) {
    return false;
  }
  *sceneKey = kRows[index].sceneKey;
  *descriptor = row_descriptors()[index];
  return true;
}

bool read_component(World *world, core::Entity entity, std::size_t index,
                    void *out, std::size_t capacity) noexcept {
  return (world != nullptr) && (index < kRowCount) && (out != nullptr) &&
         (capacity >= kRows[index].size) &&
         kRows[index].read(*world, entity, out);
}

bool write_component(World *world, core::Entity entity, std::size_t index,
                     const void *bytes) noexcept {
  return (world != nullptr) && (index < kRowCount) && (bytes != nullptr) &&
         kRows[index].write(*world, entity, bytes);
}

bool remove_component(World *world, core::Entity entity,
                      std::size_t index) noexcept {
  return (world != nullptr) && (index < kRowCount) &&
         kRows[index].remove(*world, entity);
}

} // namespace

void fill_component_services(scripting::WorldServices *services) noexcept {
  services->component_type_count = &component_type_count;
  services->component_type_at = &component_type_at;
  services->read_component = &read_component;
  services->write_component = &write_component;
  services->remove_component = &remove_component;
}

} // namespace engine::runtime

// Implements the per-entity scene codec by expanding the persistent
// component table over the scene file's component codec, as the scene
// serializer does for a whole World.

#include "scene_entity_codec.h"

#include "component_registry.h"
#include "scene_component_codec.h"
#include "serialization_util.h"

#include <cstdio>
#include <memory>
#include <new>

namespace engine::runtime {

namespace {

/// One call's decoded components and the ones they replace, per registry
/// row. Large (every persistent component twice), so it lives on the heap.
struct StagedComponents final {
#define ENGINE_STAGE_ROW(Type, Key, GetFn, AddFn, RemoveFn)                    \
  Type Type##Value{};                                                          \
  Type Type##Previous{};                                                       \
  bool Type##Present = false;                                                  \
  bool Type##HadPrevious = false;                                              \
  bool Type##Applied = false;
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_STAGE_ROW)
#undef ENGINE_STAGE_ROW
};

void put_error(char *error, std::size_t capacity, const char *text,
               const char *key) noexcept {
  if ((error != nullptr) && (capacity > 0U)) {
    std::snprintf(error, capacity, text, key);
  }
}

} // namespace

bool write_scene_entity(const World &world, Entity entity,
                        core::JsonWriter &writer) noexcept {
  ReflectedComponentDescriptors descs{};
  if (!world.is_alive(entity) ||
      !find_reflected_component_descriptors(&descs, "scene")) {
    return false;
  }
  writer.begin_object();
  writer.write_uint(kPersistentIdKey, world.persistent_id(entity));
  writer.write_key(kComponentsKey);
  writer.begin_object();
  bool ok = true;
#define ENGINE_ENTITY_WRITE_ROW(Type, Key, GetFn, AddFn, RemoveFn)             \
  if (ok) {                                                                    \
    Type component{};                                                          \
    if (world.GetFn(entity, &component)) {                                     \
      ok = encode_scene_component(writer, scene_component_key<Type>(Key),      \
                                  descs, component);                           \
    }                                                                          \
  }
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ENTITY_WRITE_ROW)
#undef ENGINE_ENTITY_WRITE_ROW
  writer.end_object();
  writer.end_object();
  return ok && !writer.failed();
}

std::size_t scene_entity_component_keys(const World &world, Entity entity,
                                        const char **out,
                                        std::size_t capacity) noexcept {
  if (!world.is_alive(entity)) {
    return 0U;
  }
  std::size_t count = 0U;
#define ENGINE_ENTITY_KEY_ROW(Type, Key, GetFn, AddFn, RemoveFn)               \
  {                                                                            \
    Type component{};                                                          \
    if (world.GetFn(entity, &component)) {                                     \
      if ((out != nullptr) && (count < capacity)) {                            \
        out[count] = scene_component_key<Type>(Key);                           \
      }                                                                        \
      ++count;                                                                 \
    }                                                                          \
  }
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ENTITY_KEY_ROW)
#undef ENGINE_ENTITY_KEY_ROW
  return count;
}

bool apply_scene_components(World &world, Entity entity,
                            const core::JsonParser &parser,
                            const core::JsonValue &components, char *error,
                            std::size_t errorCapacity) noexcept {
  if (!world.is_alive(entity)) {
    put_error(error, errorCapacity, "the entity is not alive%s", "");
    return false;
  }
  if (components.type != core::JsonValue::Type::Object) {
    put_error(error, errorCapacity, "components must be an object%s", "");
    return false;
  }
  ReflectedComponentDescriptors descs{};
  if (!find_reflected_component_descriptors(&descs, "scene")) {
    put_error(error, errorCapacity, "a component descriptor is missing%s",
              "");
    return false;
  }
  const std::unique_ptr<StagedComponents> staged(new (std::nothrow)
                                                     StagedComponents());
  if (staged == nullptr) {
    put_error(error, errorCapacity, "out of memory%s", "");
    return false;
  }

  // Decode every key before touching the entity.
  std::size_t matched = 0U;
  const char *refused = nullptr;
#define ENGINE_ENTITY_DECODE_ROW(Type, Key, GetFn, AddFn, RemoveFn)            \
  if (refused == nullptr) {                                                    \
    core::JsonValue value{};                                                   \
    if (parser.get_object_field(components, scene_component_key<Type>(Key),    \
                                &value)) {                                     \
      ++matched;                                                               \
      staged->Type##Present = decode_scene_component(                          \
          parser, value, descs, kCurrentSceneVersion, &staged->Type##Value);    \
      refused = staged->Type##Present ? nullptr                                \
                                      : scene_component_key<Type>(Key);        \
    }                                                                          \
  }
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ENTITY_DECODE_ROW)
#undef ENGINE_ENTITY_DECODE_ROW
  if (refused != nullptr) {
    put_error(error, errorCapacity, "'%s' is not a valid value", refused);
    return false;
  }
  if (matched != parser.object_size(components)) {
    put_error(error, errorCapacity,
              "a key names no persistent component%s", "");
    return false;
  }

  // Replace each present component, keeping the one it replaces.
  bool applied = true;
#define ENGINE_ENTITY_APPLY_ROW(Type, Key, GetFn, AddFn, RemoveFn)             \
  if (applied && staged->Type##Present) {                                      \
    staged->Type##HadPrevious = world.GetFn(entity, &staged->Type##Previous);  \
    if (staged->Type##HadPrevious) {                                           \
      static_cast<void>(world.RemoveFn(entity));                               \
    }                                                                          \
    applied = world.AddFn(entity, staged->Type##Value);                        \
    staged->Type##Applied = applied;                                           \
    if (!applied) {                                                            \
      refused = scene_component_key<Type>(Key);                                \
      if (staged->Type##HadPrevious) {                                         \
        static_cast<void>(world.AddFn(entity, staged->Type##Previous));        \
      }                                                                        \
    }                                                                          \
  }
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ENTITY_APPLY_ROW)
#undef ENGINE_ENTITY_APPLY_ROW
  if (applied) {
    return true;
  }

  // A refused add restores every component replaced before it.
#define ENGINE_ENTITY_RESTORE_ROW(Type, Key, GetFn, AddFn, RemoveFn)           \
  if (staged->Type##Applied) {                                                 \
    static_cast<void>(world.RemoveFn(entity));                                 \
    if (staged->Type##HadPrevious) {                                           \
      static_cast<void>(world.AddFn(entity, staged->Type##Previous));          \
    }                                                                          \
  }
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ENTITY_RESTORE_ROW)
#undef ENGINE_ENTITY_RESTORE_ROW
  put_error(error, errorCapacity, "the World refused '%s'", refused);
  return false;
}

} // namespace engine::runtime

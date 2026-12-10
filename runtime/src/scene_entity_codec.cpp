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

/// One registry row's decoded component, the one it replaces, and how far
/// applying it got.
template <typename Type> struct StagedRow final {
  Type value{};
  Type previous{};
  bool present = false;
  bool hadPrevious = false;
  bool applied = false;
};

/// One call's decoded components and the ones they replace, per registry
/// row. Large (every persistent component twice), so it lives on the heap.
struct StagedComponents final {
#define ENGINE_STAGE_ROW(Type, Key, GetFn, AddFn, RemoveFn)                    \
  StagedRow<Type> Type##Row{};
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_STAGE_ROW)
#undef ENGINE_STAGE_ROW
};

/// What decoding has seen so far: the keys it matched and the first it
/// refused.
struct DecodeState final {
  std::size_t matched = 0U;
  const char *refused = nullptr;
};

void put_error(char *error, std::size_t capacity, const char *text,
               const char *key) noexcept {
  if ((error != nullptr) && (capacity > 0U)) {
    std::snprintf(error, capacity, text, key);
  }
}

// Each registry row expands to one call of these, so the functions that
// expand the table stay as simple as one row however many rows it has.

template <typename Type, typename Get>
void write_row(const char *key, const ReflectedComponentDescriptors &descs,
               core::JsonWriter &writer, Get get, bool *ok) noexcept {
  Type component{};
  if (*ok && get(&component)) {
    *ok = encode_scene_component(writer, key, descs, component);
  }
}

template <typename Type, typename Get>
void key_row(const char *key, Get get, const char **out, std::size_t capacity,
             std::size_t *count) noexcept {
  Type component{};
  if (!get(&component)) {
    return;
  }
  if ((out != nullptr) && (*count < capacity)) {
    out[*count] = key;
  }
  ++*count;
}

template <typename Type>
void decode_row(const char *key, const core::JsonParser &parser,
                const core::JsonValue &components,
                const ReflectedComponentDescriptors &descs,
                StagedRow<Type> *row, DecodeState *state) noexcept {
  core::JsonValue value{};
  if ((state->refused != nullptr) ||
      !parser.get_object_field(components, key, &value)) {
    return;
  }
  ++state->matched;
  row->present = decode_scene_component(parser, value, descs,
                                        kCurrentSceneVersion, &row->value);
  if (!row->present) {
    state->refused = key;
  }
}

/// Replaces the row's component with the decoded one, keeping the one it
/// replaces; a refused add puts that one back and names the key.
template <typename Type, typename Get, typename Add, typename Remove>
void apply_row(const char *key, StagedRow<Type> *row, Get get, Add add,
               Remove remove, const char **refused) noexcept {
  if ((*refused != nullptr) || !row->present) {
    return;
  }
  row->hadPrevious = get(&row->previous);
  if (row->hadPrevious) {
    static_cast<void>(remove());
  }
  row->applied = add(row->value);
  if (row->applied) {
    return;
  }
  *refused = key;
  if (row->hadPrevious) {
    static_cast<void>(add(row->previous));
  }
}

template <typename Type, typename Add, typename Remove>
void restore_row(const StagedRow<Type> &row, Add add, Remove remove) noexcept {
  if (!row.applied) {
    return;
  }
  static_cast<void>(remove());
  if (row.hadPrevious) {
    static_cast<void>(add(row.previous));
  }
}

/// The World's read, add and remove of one row's component on `entity`.
#define ENGINE_ENTITY_ROW_GET(Type, GetFn)                                     \
  [&](Type *component) noexcept { return world.GetFn(entity, component); }
#define ENGINE_ENTITY_ROW_EDIT(Type, AddFn, RemoveFn)                          \
  [&](const Type &component) noexcept {                                        \
    return world.AddFn(entity, component);                                     \
  },                                                                           \
      [&]() noexcept { return world.RemoveFn(entity); }

/// Decodes every key of `components` before anything is touched: false,
/// with the reason in `error`, for a value that will not decode or a key
/// that names no persistent component.
bool decode_components(const core::JsonParser &parser,
                       const core::JsonValue &components,
                       const ReflectedComponentDescriptors &descs,
                       StagedComponents *staged, char *error,
                       std::size_t errorCapacity) noexcept {
  DecodeState state{};
#define ENGINE_ENTITY_DECODE_ROW(Type, Key, GetFn, AddFn, RemoveFn)            \
  decode_row<Type>(scene_component_key<Type>(Key), parser, components, descs,  \
                   &staged->Type##Row, &state);
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ENTITY_DECODE_ROW)
#undef ENGINE_ENTITY_DECODE_ROW
  if (state.refused != nullptr) {
    put_error(error, errorCapacity, "'%s' is not a valid value", state.refused);
    return false;
  }
  if (state.matched != parser.object_size(components)) {
    put_error(error, errorCapacity, "a key names no persistent component%s",
              "");
    return false;
  }
  return true;
}

/// Replaces each decoded component in table order; on a refusal, restores
/// every one replaced before it and returns the refused key.
const char *apply_staged(World &world, Entity entity,
                         StagedComponents *staged) noexcept {
  const char *refused = nullptr;
#define ENGINE_ENTITY_APPLY_ROW(Type, Key, GetFn, AddFn, RemoveFn)             \
  apply_row<Type>(scene_component_key<Type>(Key), &staged->Type##Row,          \
                  ENGINE_ENTITY_ROW_GET(Type, GetFn),                          \
                  ENGINE_ENTITY_ROW_EDIT(Type, AddFn, RemoveFn), &refused);
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ENTITY_APPLY_ROW)
#undef ENGINE_ENTITY_APPLY_ROW
  if (refused == nullptr) {
    return nullptr;
  }
#define ENGINE_ENTITY_RESTORE_ROW(Type, Key, GetFn, AddFn, RemoveFn)           \
  restore_row<Type>(staged->Type##Row,                                         \
                    ENGINE_ENTITY_ROW_EDIT(Type, AddFn, RemoveFn));
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_ENTITY_RESTORE_ROW)
#undef ENGINE_ENTITY_RESTORE_ROW
  return refused;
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
  write_row<Type>(scene_component_key<Type>(Key), descs, writer,               \
                  ENGINE_ENTITY_ROW_GET(Type, GetFn), &ok);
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
  key_row<Type>(scene_component_key<Type>(Key),                                \
                ENGINE_ENTITY_ROW_GET(Type, GetFn), out, capacity, &count);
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
  if (!decode_components(parser, components, descs, staged.get(), error,
                         errorCapacity)) {
    return false;
  }
  const char *const refused = apply_staged(world, entity, staged.get());
  if (refused == nullptr) {
    return true;
  }
  put_error(error, errorCapacity, "the World refused '%s'", refused);
  return false;
}

#undef ENGINE_ENTITY_ROW_GET
#undef ENGINE_ENTITY_ROW_EDIT

} // namespace engine::runtime

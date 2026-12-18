// Implements Lua's component views declared in component_view_bindings.h.
// A view is a copy of the component taken when it was got, read through
// any write still queued for it, so it shows what engine.* getters show.
// Its fields are read and written by the reflected descriptor's offsets
// and kinds; a write changes the copy and then gives the entity the whole
// component through the deferred queue, as every engine.* setter does.

#include "component_view_bindings.h"
#include "script_function.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "deferred_mutations.h"
#include "entity_handle.h"
#include "engine/core/reflect.h"
#include "engine/scripting/services/world_services.h"
#include "lua_math_values.h"
#include "runtime_binding.h"

extern "C" {
#include "lauxlib.h"
}

namespace engine::scripting {

namespace {

constexpr const char *kViewType = "engine.ComponentView";

/// A view's header; the component's bytes follow it in the same userdata.
struct ViewHeader final {
  const core::TypeDescriptor *descriptor = nullptr;
  const char *sceneKey = nullptr;
  runtime::Entity entity{};
  /// The type's registry row.
  std::size_t index = 0U;
};

/// The bytes after the header, aligned for any component.
constexpr std::size_t kBytesOffset =
    (sizeof(ViewHeader) + alignof(std::max_align_t) - 1U) &
    ~(alignof(std::max_align_t) - 1U);

/// The type whose scene key is `key`: its index, key and descriptor.
bool find_type(const char *key, std::size_t *index, const char **sceneKey,
               const core::TypeDescriptor **descriptor) noexcept {
  const WorldServices *services = runtime_binding().worldServices;
  if ((key == nullptr) || (services == nullptr) ||
      (services->component_type_count == nullptr)) {
    return false;
  }
  const std::size_t count = services->component_type_count();
  for (std::size_t i = 0U; i < count; ++i) {
    if (services->component_type_at(i, sceneKey, descriptor) &&
        (*descriptor != nullptr) && (std::strcmp(*sceneKey, key) == 0)) {
      *index = i;
      return true;
    }
  }
  return false;
}

/// Pushes a view of `entity`'s component of the registry type at `index`,
/// or nil when the entity has none.
void push_view(lua_State *state, runtime::Entity entity, std::size_t index,
               const char *sceneKey,
               const core::TypeDescriptor *descriptor) noexcept {
  auto *header = static_cast<ViewHeader *>(
      lua_newuserdatauv(state, kBytesOffset + descriptor->size, 0));
  *header = ViewHeader{descriptor, sceneKey, entity, index};
  void *bytes = reinterpret_cast<unsigned char *>(header) + kBytesOffset;
  if (!latest_component_bytes(entity, index, bytes, descriptor->size)) {
    lua_pop(state, 1);
    lua_pushnil(state);
    return;
  }
  luaL_setmetatable(state, kViewType);
}

// engine.get_component(entity, type) → view or nil: `type` is a scene
// key, as Components names it. nil when the entity has none; an unknown
// type is an error.
int lua_engine_get_component(lua_State *state) noexcept {
  runtime::Entity entity{};
  const char *key = luaL_checkstring(state, 2);
  std::size_t index = 0U;
  const char *sceneKey = nullptr;
  const core::TypeDescriptor *descriptor = nullptr;
  if (!runtime_bound() || !read_entity(state, 1, &entity)) {
    lua_pushnil(state);
    return 1;
  }
  if (!find_type(key, &index, &sceneKey, &descriptor)) {
    return luaL_error(state, "get_component: no component type named '%s'",
                      key);
  }
  push_view(state, entity, index, sceneKey, descriptor);
  return 1;
}

/// Pushes the field's value by its kind.
void push_field(lua_State *state, const core::TypeField &field,
                const unsigned char *at) noexcept {
  float f[4] = {};
  switch (field.kind) {
  case core::TypeField::Kind::Float:
    std::memcpy(f, at, sizeof(float));
    lua_pushnumber(state, static_cast<lua_Number>(f[0]));
    return;
  case core::TypeField::Kind::Int32: {
    std::int32_t value = 0;
    std::memcpy(&value, at, sizeof(value));
    lua_pushinteger(state, static_cast<lua_Integer>(value));
    return;
  }
  case core::TypeField::Kind::Uint32: {
    std::uint32_t value = 0U;
    std::memcpy(&value, at, sizeof(value));
    lua_pushinteger(state, static_cast<lua_Integer>(value));
    return;
  }
  case core::TypeField::Kind::Bool: {
    bool value = false;
    std::memcpy(&value, at, sizeof(value));
    lua_pushboolean(state, value ? 1 : 0);
    return;
  }
  case core::TypeField::Kind::Vec2:
    std::memcpy(f, at, 2U * sizeof(float));
    push_vec2_value(state, math::Vec2(f[0], f[1]));
    return;
  case core::TypeField::Kind::Vec3:
    std::memcpy(f, at, 3U * sizeof(float));
    push_vec3_value(state, math::Vec3(f[0], f[1], f[2]));
    return;
  case core::TypeField::Kind::Vec4:
  case core::TypeField::Kind::Quat: {
    std::memcpy(f, at, 4U * sizeof(float));
    if (field.kind == core::TypeField::Kind::Quat) {
      math::Quat q{};
      std::memcpy(&q, at, sizeof(q));
      push_quat_value(state, q);
      return;
    }
    // No vec4 value exists in Lua; a table of x, y, z and w stands in.
    lua_createtable(state, 0, 4);
    const char *names[] = {"x", "y", "z", "w"};
    for (int i = 0; i < 4; ++i) {
      lua_pushnumber(state, static_cast<lua_Number>(f[i]));
      lua_setfield(state, -2, names[i]);
    }
    return;
  }
  }
  lua_pushnil(state);
}

/// The reflected field named `name`, or null.
const core::TypeField *find_field(const ViewHeader &header,
                                  const char *name) noexcept {
  for (std::size_t i = 0U; i < header.descriptor->fieldCount; ++i) {
    const core::TypeField &field = header.descriptor->fields[i];
    if (std::strcmp(field.name, name) == 0) {
      return &field;
    }
  }
  return nullptr;
}

/// Reads one number of a vec4 table's `key`; false when it is missing.
bool table_float(lua_State *state, int table, const char *key,
                 float *out) noexcept {
  lua_getfield(state, table, key);
  const bool present = lua_isnumber(state, -1) != 0;
  if (present) {
    *out = static_cast<float>(lua_tonumber(state, -1));
  }
  lua_pop(state, 1);
  return present;
}

/// Stores the integer at stack index 3 into an Int32 or Uint32 field;
/// false when it is not an integer or does not fit.
bool store_integer(lua_State *state, const core::TypeField &field,
                   unsigned char *at) noexcept {
  int isInteger = 0;
  const lua_Integer value = lua_tointegerx(state, 3, &isInteger);
  const bool isSigned = field.kind == core::TypeField::Kind::Int32;
  const lua_Integer low = isSigned ? INT32_MIN : 0;
  const lua_Integer high = isSigned ? INT32_MAX : UINT32_MAX;
  if ((isInteger == 0) || (value < low) || (value > high)) {
    return false;
  }
  if (isSigned) {
    const auto narrow = static_cast<std::int32_t>(value);
    std::memcpy(at, &narrow, sizeof(narrow));
  } else {
    const auto narrow = static_cast<std::uint32_t>(value);
    std::memcpy(at, &narrow, sizeof(narrow));
  }
  return true;
}

/// Stores the vec2, vec3, quat or {x, y, z, w} table at stack index 3
/// into a field of that kind; false for any other value.
bool store_vector(lua_State *state, const core::TypeField &field,
                  unsigned char *at) noexcept {
  float f[4] = {};
  math::Vec2 v2{};
  math::Vec3 v3{};
  math::Quat q{};
  switch (field.kind) {
  case core::TypeField::Kind::Vec2:
    if (!to_vec2_value(state, 3, &v2)) {
      return false;
    }
    f[0] = v2.x;
    f[1] = v2.y;
    break;
  case core::TypeField::Kind::Vec3:
    if (!to_vec3_value(state, 3, &v3)) {
      return false;
    }
    f[0] = v3.x;
    f[1] = v3.y;
    f[2] = v3.z;
    break;
  case core::TypeField::Kind::Quat:
    if (!to_quat_value(state, 3, &q)) {
      return false;
    }
    std::memcpy(f, &q, sizeof(q));
    break;
  default:
    if (!lua_istable(state, 3) || !table_float(state, 3, "x", &f[0]) ||
        !table_float(state, 3, "y", &f[1]) ||
        !table_float(state, 3, "z", &f[2]) ||
        !table_float(state, 3, "w", &f[3])) {
      return false;
    }
    break;
  }
  std::memcpy(at, f, field.size);
  return true;
}

/// Stores the value at stack index 3 into the field at `at` by its kind;
/// false when the value is not of that kind or out of its range.
bool store_field(lua_State *state, const core::TypeField &field,
                 unsigned char *at) noexcept {
  switch (field.kind) {
  case core::TypeField::Kind::Float: {
    if (lua_type(state, 3) != LUA_TNUMBER) {
      return false;
    }
    const auto value = static_cast<float>(lua_tonumber(state, 3));
    std::memcpy(at, &value, sizeof(value));
    return true;
  }
  case core::TypeField::Kind::Int32:
  case core::TypeField::Kind::Uint32:
    return store_integer(state, field, at);
  case core::TypeField::Kind::Bool: {
    if (!lua_isboolean(state, 3)) {
      return false;
    }
    const bool value = lua_toboolean(state, 3) != 0;
    std::memcpy(at, &value, sizeof(value));
    return true;
  }
  case core::TypeField::Kind::Vec2:
  case core::TypeField::Kind::Vec3:
  case core::TypeField::Kind::Vec4:
  case core::TypeField::Kind::Quat:
    return store_vector(state, field, at);
  }
  return false;
}

int view_index(lua_State *state) noexcept {
  const auto *header =
      static_cast<const ViewHeader *>(luaL_checkudata(state, 1, kViewType));
  const char *name = luaL_checkstring(state, 2);
  const core::TypeField *field = find_field(*header, name);
  if (field == nullptr) {
    return luaL_error(state, "%s has no field '%s' a script can read",
                      header->sceneKey, name);
  }
  const auto *bytes =
      reinterpret_cast<const unsigned char *>(header) + kBytesOffset;
  push_field(state, *field, bytes + field->offset);
  return 1;
}

// view.field = value: changes the view's copy, then gives the entity the
// whole component, now or at the next flush, as the engine.* setters do.
// A Transform write is a teleport, as set_position's is. A refused value
// leaves the copy unchanged and raises an error.
int view_newindex(lua_State *state) noexcept {
  auto *header =
      static_cast<ViewHeader *>(luaL_checkudata(state, 1, kViewType));
  const char *name = luaL_checkstring(state, 2);
  const core::TypeField *field = find_field(*header, name);
  if (field == nullptr) {
    return luaL_error(state, "%s has no field '%s' a script can write",
                      header->sceneKey, name);
  }
  if (header->descriptor->size > kMaxQueuedComponentBytes) {
    return luaL_error(state, "%s is too large for a script to write",
                      header->sceneKey);
  }
  auto *bytes = reinterpret_cast<unsigned char *>(header) + kBytesOffset;
  alignas(std::max_align_t) unsigned char before[kMaxQueuedComponentBytes];
  std::memcpy(before, bytes, header->descriptor->size);
  if (!store_field(state, *field, bytes + field->offset)) {
    return luaL_error(state, "%s.%s: %s is not a value this field holds",
                      header->sceneKey, name, luaL_typename(state, 3));
  }
  const bool teleport =
      header->index == component_type_index_of<runtime::Transform>();
  if (!apply_or_queue_component_bytes(header->entity, header->index, bytes,
                                      teleport)) {
    std::memcpy(bytes, before, header->descriptor->size);
    return luaL_error(state, "%s.%s: the entity refused the value",
                      header->sceneKey, name);
  }
  return 0;
}

int view_tostring(lua_State *state) noexcept {
  const auto *header =
      static_cast<const ViewHeader *>(luaL_checkudata(state, 1, kViewType));
  lua_pushfstring(state, "ComponentView(%s)", header->sceneKey);
  return 1;
}

// Components.<Name> → "<Name>" for every type a view can show, nil else,
// resolved on access so it names what the bound runtime registers.
int components_index(lua_State *state) noexcept {
  std::size_t index = 0U;
  const char *sceneKey = nullptr;
  const core::TypeDescriptor *descriptor = nullptr;
  if (find_type(luaL_checkstring(state, 2), &index, &sceneKey, &descriptor)) {
    lua_pushstring(state, sceneKey);
  } else {
    lua_pushnil(state);
  }
  return 1;
}

} // namespace

void push_component_view(lua_State *state, runtime::Entity entity,
                         const char *sceneKey) noexcept {
  std::size_t index = 0U;
  const char *key = nullptr;
  const core::TypeDescriptor *descriptor = nullptr;
  if (!runtime_bound() || (entity == runtime::kInvalidEntity) ||
      !find_type(sceneKey, &index, &key, &descriptor)) {
    lua_pushnil(state);
    return;
  }
  push_view(state, entity, index, key, descriptor);
}

namespace {

/// The engine-table functions this module registers.
constexpr ScriptFunction kComponentViewFunctions[] = {
    {"get_component", &lua_engine_get_component, nullptr},
};

} // namespace

void register_component_view_bindings(lua_State *state) noexcept {
  register_script_functions(state, kComponentViewFunctions);
  if (luaL_newmetatable(state, kViewType) != 0) {
    lua_pushcfunction(state, &view_index);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, &view_newindex);
    lua_setfield(state, -2, "__newindex");
    lua_pushcfunction(state, &view_tostring);
    lua_setfield(state, -2, "__tostring");
  }
  lua_pop(state, 1);
  lua_newtable(state);
  lua_newtable(state);
  lua_pushcfunction(state, &components_index);
  lua_setfield(state, -2, "__index");
  lua_setmetatable(state, -2);
  lua_setglobal(state, "Components");
}

} // namespace engine::scripting

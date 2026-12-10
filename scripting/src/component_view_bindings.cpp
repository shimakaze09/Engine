// Implements Lua's component views declared in component_view_bindings.h.
// A view is a copy of the component taken when it was got, read through
// any write still queued for it, so it shows what engine.* getters show;
// its fields are read by the reflected descriptor's offsets and kinds.

#include "component_view_bindings.h"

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
};

/// The bytes after the header, aligned for any component.
constexpr std::size_t kBytesOffset =
    (sizeof(ViewHeader) + alignof(std::max_align_t) - 1U) &
    ~(alignof(std::max_align_t) - 1U);

/// Reads a component through any write still queued for it, for the types
/// the queue holds; the others read the World.
struct LatestRow final {
  const char *reflectedName;
  bool (*read)(runtime::Entity entity, void *out) noexcept;
};

template <typename T, bool (*Read)(runtime::Entity, T *) noexcept>
bool latest_row(runtime::Entity entity, void *out) noexcept {
  return Read(entity, static_cast<T *>(out));
}

constexpr LatestRow kLatestRows[] = {
    {"engine::runtime::Transform",
     &latest_row<runtime::Transform, &latest_transform>},
    {"engine::runtime::RigidBody",
     &latest_row<runtime::RigidBody, &latest_rigid_body>},
    {"engine::runtime::Collider",
     &latest_row<runtime::Collider, &latest_collider>},
    {"engine::runtime::MeshComponent",
     &latest_row<runtime::MeshComponent, &latest_mesh_component>},
    {"engine::runtime::NameComponent",
     &latest_row<runtime::NameComponent, &latest_name_component>},
    {"engine::runtime::LightComponent",
     &latest_row<runtime::LightComponent, &latest_light_component>},
    {"engine::runtime::PointLightComponent",
     &latest_row<runtime::PointLightComponent, &latest_point_light_component>},
    {"engine::runtime::SpotLightComponent",
     &latest_row<runtime::SpotLightComponent, &latest_spot_light_component>},
    {"engine::runtime::SpringArmComponent",
     &latest_row<math::SpringArmComponent, &latest_spring_arm>},
    {"engine::runtime::CameraComponent",
     &latest_row<math::CameraComponent, &latest_camera_component>},
    {"engine::runtime::TagSetComponent",
     &latest_row<math::TagSetComponent, &latest_tag_set_component>},
    {"engine::runtime::CharacterControllerComponent",
     &latest_row<math::CharacterControllerComponent,
                 &latest_character_controller>},
};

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

/// Copies the entity's component into `out`, through a queued write when
/// the queue holds the type.
bool read_latest(runtime::Entity entity, std::size_t index,
                 const core::TypeDescriptor &descriptor, void *out) noexcept {
  for (const LatestRow &row : kLatestRows) {
    if (std::strcmp(row.reflectedName, descriptor.name) == 0) {
      return row.read(entity, out);
    }
  }
  const ScriptingRuntimeBinding &binding = runtime_binding();
  return binding.worldServices->read_component(binding.world, entity, index,
                                               out, descriptor.size);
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
  auto *header = static_cast<ViewHeader *>(
      lua_newuserdatauv(state, kBytesOffset + descriptor->size, 0));
  *header = ViewHeader{descriptor, sceneKey};
  void *bytes = reinterpret_cast<unsigned char *>(header) + kBytesOffset;
  if (!read_latest(entity, index, *descriptor, bytes)) {
    lua_pop(state, 1);
    lua_pushnil(state);
    return 1;
  }
  luaL_setmetatable(state, kViewType);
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

int view_index(lua_State *state) noexcept {
  const auto *header =
      static_cast<const ViewHeader *>(luaL_checkudata(state, 1, kViewType));
  const char *name = luaL_checkstring(state, 2);
  const auto *bytes =
      reinterpret_cast<const unsigned char *>(header) + kBytesOffset;
  for (std::size_t i = 0U; i < header->descriptor->fieldCount; ++i) {
    const core::TypeField &field = header->descriptor->fields[i];
    if (std::strcmp(field.name, name) == 0) {
      push_field(state, field, bytes + field.offset);
      return 1;
    }
  }
  return luaL_error(state, "%s has no field '%s' a script can read",
                    header->sceneKey, name);
}

int view_newindex(lua_State *state) noexcept {
  const auto *header =
      static_cast<const ViewHeader *>(luaL_checkudata(state, 1, kViewType));
  return luaL_error(state,
                    "a %s view is read-only; set it through engine.* for now",
                    header->sceneKey);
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

void register_component_view_bindings(lua_State *state) noexcept {
  lua_pushcfunction(state, &lua_engine_get_component);
  lua_setfield(state, -2, "get_component");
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

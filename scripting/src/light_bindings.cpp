// Implements light Lua bindings (directional, point, and spot light
// components)
// for the scripting module. Split out of scripting.cpp (REVIEW_FINDINGS A3).

#include "light_bindings.h"
#include "script_function.h"

#include "binding_util.h"
#include "deferred_mutations.h"
#include "entity_handle.h"
#include "lua_state.h"
#include "runtime_binding.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>

#include "engine/core/logging.h"
#include "engine/core/string_util.h"
#include "engine/math/quat.h"

namespace engine::scripting {

namespace {

int lua_engine_add_light(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const char *typeStr =
      lua_isstring(state, 2) ? lua_tostring(state, 2) : nullptr;
  runtime::LightComponent light{};
  if ((typeStr != nullptr) && (std::strcmp(typeStr, "point") == 0)) {
    light.type = runtime::LightType::Point;
  } else {
    light.type = runtime::LightType::Directional;
  }
  const bool ok = apply_or_queue_component(entity, light);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

int lua_engine_remove_light(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const bool ok =
      apply_or_queue_remove_component<runtime::LightComponent>(entity);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

int lua_engine_set_light_color(lua_State *state) noexcept {
  runtime::Entity entity{};
  math::Vec3 color{};
  int vectorArg = 2;
  if (!read_entity(state, 1, &entity) || !read_vec3_arg(state, &vectorArg, &color)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::LightComponent light{};
  if (!latest_component(entity, &light)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  light.color = color;
  const bool ok = apply_or_queue_component(entity, light);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// get_light_color/get_light_intensity read through any same-frame
// queued light-component write instead of only the committed snapshot.
int lua_engine_get_light_color(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::LightComponent light{};
  if (!latest_component(entity, &light)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushnumber(state, static_cast<lua_Number>(light.color.x));
  lua_pushnumber(state, static_cast<lua_Number>(light.color.y));
  lua_pushnumber(state, static_cast<lua_Number>(light.color.z));
  return 3;
}

int lua_engine_set_light_intensity(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity) || !lua_isnumber(state, 2)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::LightComponent light{};
  if (!latest_component(entity, &light)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  light.intensity = static_cast<float>(lua_tonumber(state, 2));
  const bool ok = apply_or_queue_component(entity, light);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

int lua_engine_get_light_intensity(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::LightComponent light{};
  if (!latest_component(entity, &light)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushnumber(state, static_cast<lua_Number>(light.intensity));
  return 1;
}

int lua_engine_set_light_direction(lua_State *state) noexcept {
  runtime::Entity entity{};
  math::Vec3 dir{};
  int vectorArg = 2;
  if (!read_entity(state, 1, &entity) || !read_vec3_arg(state, &vectorArg, &dir)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::LightComponent light{};
  if (!latest_component(entity, &light)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  light.direction = dir;
  const bool ok = apply_or_queue_component(entity, light);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// --- PointLightComponent bindings ---

// Lua: engine.add_point_light(entity, r, g, b, intensity, radius
//                             [, cast_shadow]) → boolean
static int lua_engine_add_point_light(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::PointLightComponent comp{};
  int arg = 2;
  if (!read_vec3_arg(state, &arg, &comp.color) ||
      !read_finite_number_arg(state, arg, &comp.intensity) ||
      !read_finite_number_arg(state, arg + 1, &comp.radius)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  comp.castShadow = lua_toboolean(state, arg + 2) != 0;
  const bool ok = apply_or_queue_component(entity, comp);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// Lua: engine.get_point_light(entity) → r, g, b, intensity, radius,
//                                       cast_shadow or nil
static int lua_engine_get_point_light(lua_State *state) noexcept {
  if (lua_gettop(state) < 1) {
    lua_pushnil(state);
    return 1;
  }
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::PointLightComponent comp{};
  if (!latest_component(entity, &comp)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushnumber(state, static_cast<lua_Number>(comp.color.x));
  lua_pushnumber(state, static_cast<lua_Number>(comp.color.y));
  lua_pushnumber(state, static_cast<lua_Number>(comp.color.z));
  lua_pushnumber(state, static_cast<lua_Number>(comp.intensity));
  lua_pushnumber(state, static_cast<lua_Number>(comp.radius));
  lua_pushboolean(state, comp.castShadow ? 1 : 0);
  return 6;
}

// Lua: engine.set_point_light(entity, r, g, b, intensity, radius
//                             [, cast_shadow]) → boolean
static int lua_engine_set_point_light(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::PointLightComponent existing{};
  if (!latest_component(entity, &existing)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::PointLightComponent comp{};
  int arg = 2;
  if (!read_vec3_arg(state, &arg, &comp.color) ||
      !read_finite_number_arg(state, arg, &comp.intensity) ||
      !read_finite_number_arg(state, arg + 1, &comp.radius)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  comp.castShadow = lua_toboolean(state, arg + 2) != 0;
  const bool ok = apply_or_queue_component(entity, comp);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// Lua: engine.remove_point_light(entity) → boolean
static int lua_engine_remove_point_light(lua_State *state) noexcept {
  if (lua_gettop(state) < 1) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const bool ok =
      apply_or_queue_remove_component<runtime::PointLightComponent>(entity);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// --- SpotLightComponent bindings ---

// Lua: engine.add_spot_light(entity, r, g, b, dx, dy, dz, intensity, radius,
//                            innerAngle, outerAngle [, cast_shadow]) → boolean
static int lua_engine_add_spot_light(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::SpotLightComponent comp{};
  int arg = 2;
  if (!read_vec3_arg(state, &arg, &comp.color) ||
      !read_vec3_arg(state, &arg, &comp.direction) ||
      !read_finite_number_arg(state, arg, &comp.intensity) ||
      !read_finite_number_arg(state, arg + 1, &comp.radius) ||
      !read_finite_number_arg(state, arg + 2, &comp.innerConeAngle) ||
      !read_finite_number_arg(state, arg + 3, &comp.outerConeAngle)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  comp.castShadow = lua_toboolean(state, arg + 4) != 0;
  const bool ok = apply_or_queue_component(entity, comp);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// Lua: engine.get_spot_light(entity) → r, g, b, dx, dy, dz, intensity, radius,
//                                      innerAngle, outerAngle, cast_shadow
//                                      or nil
static int lua_engine_get_spot_light(lua_State *state) noexcept {
  if (lua_gettop(state) < 1) {
    lua_pushnil(state);
    return 1;
  }
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::SpotLightComponent comp{};
  if (!latest_component(entity, &comp)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushnumber(state, static_cast<lua_Number>(comp.color.x));
  lua_pushnumber(state, static_cast<lua_Number>(comp.color.y));
  lua_pushnumber(state, static_cast<lua_Number>(comp.color.z));
  lua_pushnumber(state, static_cast<lua_Number>(comp.direction.x));
  lua_pushnumber(state, static_cast<lua_Number>(comp.direction.y));
  lua_pushnumber(state, static_cast<lua_Number>(comp.direction.z));
  lua_pushnumber(state, static_cast<lua_Number>(comp.intensity));
  lua_pushnumber(state, static_cast<lua_Number>(comp.radius));
  lua_pushnumber(state, static_cast<lua_Number>(comp.innerConeAngle));
  lua_pushnumber(state, static_cast<lua_Number>(comp.outerConeAngle));
  lua_pushboolean(state, comp.castShadow ? 1 : 0);
  return 11;
}

// Lua: engine.set_spot_light(entity, r, g, b, dx, dy, dz, intensity, radius,
//                            innerAngle, outerAngle [, cast_shadow]) → boolean
static int lua_engine_set_spot_light(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::SpotLightComponent existing{};
  if (!latest_component(entity, &existing)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::SpotLightComponent comp{};
  int arg = 2;
  if (!read_vec3_arg(state, &arg, &comp.color) ||
      !read_vec3_arg(state, &arg, &comp.direction) ||
      !read_finite_number_arg(state, arg, &comp.intensity) ||
      !read_finite_number_arg(state, arg + 1, &comp.radius) ||
      !read_finite_number_arg(state, arg + 2, &comp.innerConeAngle) ||
      !read_finite_number_arg(state, arg + 3, &comp.outerConeAngle)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  comp.castShadow = lua_toboolean(state, arg + 4) != 0;
  const bool ok = apply_or_queue_component(entity, comp);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// Lua: engine.remove_spot_light(entity) → boolean
static int lua_engine_remove_spot_light(lua_State *state) noexcept {
  if (lua_gettop(state) < 1) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const bool ok =
      apply_or_queue_remove_component<runtime::SpotLightComponent>(entity);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

} // namespace

/// Registers this module's engine-table bindings; expects the table at the
/// top of the Lua stack.
namespace {

/// The engine-table functions this module registers.
constexpr ScriptFunction kLightFunctions[] = {
    {"add_light", &lua_engine_add_light,
     "fun(entity: Entity, type?: \"directional\"|\"point\"): boolean"},
    {"remove_light", &lua_engine_remove_light, "fun(entity: Entity): boolean"},
    {"set_light_color", &lua_engine_set_light_color,
     "fun(entity: Entity, r: number|vec3, g?: number, b?: number): boolean"},
    {"get_light_color", &lua_engine_get_light_color,
     "fun(entity: Entity): number?, number?, number?"},
    {"set_light_intensity", &lua_engine_set_light_intensity,
     "fun(entity: Entity, intensity: number): boolean"},
    {"get_light_intensity", &lua_engine_get_light_intensity,
     "fun(entity: Entity): number?"},
    {"set_light_direction", &lua_engine_set_light_direction,
     "fun(entity: Entity, x: number|vec3, y?: number, z?: number): boolean"},
    {"add_point_light", &lua_engine_add_point_light,
     "fun(entity: Entity, ...: number|vec3|boolean): boolean"},
    {"get_point_light", &lua_engine_get_point_light,
     "fun(entity: Entity): number?, number?, number?, number?, number?, "
     "boolean?"},
    {"set_point_light", &lua_engine_set_point_light,
     "fun(entity: Entity, ...: number|vec3|boolean): boolean"},
    {"remove_point_light", &lua_engine_remove_point_light,
     "fun(entity: Entity): boolean"},
    {"add_spot_light", &lua_engine_add_spot_light,
     "fun(entity: Entity, ...: number|vec3|boolean): boolean"},
    {"get_spot_light", &lua_engine_get_spot_light,
     "fun(entity: Entity): number?, number?, number?, number?, number?, "
     "number?, number?, number?, number?, number?, boolean?"},
    {"set_spot_light", &lua_engine_set_spot_light,
     "fun(entity: Entity, ...: number|vec3|boolean): boolean"},
    {"remove_spot_light", &lua_engine_remove_spot_light,
     "fun(entity: Entity): boolean"},
};

} // namespace

void register_light_bindings(lua_State *state) noexcept {
  register_script_functions(state, kLightFunctions);
}

} // namespace engine::scripting

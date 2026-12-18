// Implements the physics scene-query Lua bindings: raycasts, overlaps and
// sweeps, each filtered by an optional layer mask and skip entity.

#include "physics_query_bindings.h"
#include "script_function.h"

#include "binding_util.h"
#include "entity_handle.h"
#include "runtime_binding.h"

extern "C" {
#include "lua.h"
}

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "engine/core/logging.h"
#include "engine/scripting/services/physics_services.h"

namespace engine::scripting {

bool read_layer_bits(lua_State *state, int index, const char *what,
                     std::uint32_t *out) noexcept {
  int isInteger = 0;
  const lua_Integer value = (lua_type(state, index) == LUA_TNUMBER)
                                ? lua_tointegerx(state, index, &isInteger)
                                : 0;
  constexpr lua_Integer kLimit = static_cast<lua_Integer>(0x100000000LL);
  if ((isInteger == 0) || (value >= kLimit) || (value < -kLimit)) {
    char message[160] = {};
    std::snprintf(message, sizeof(message),
                  "%s is not an integer of 32 layer bits", what);
    core::log_message(core::LogLevel::Warning, "scripting", message);
    return false;
  }
  *out = static_cast<std::uint32_t>(static_cast<std::uint64_t>(value) &
                                    0xFFFFFFFFULL);
  return true;
}

namespace {

/// Reads an optional query mask: absent or nil is every layer, anything
/// else must be layer bits. A present but malformed mask fails the query
/// rather than silently hitting every layer.
bool read_optional_layer_mask(lua_State *state, int index,
                              std::uint32_t *out) noexcept {
  *out = 0xFFFFFFFFU;
  if (lua_isnoneornil(state, index)) {
    return true;
  }
  return read_layer_bits(state, index, "query mask", out);
}

/// Decodes the optional trailing skip-entity argument for a query binding.
/// Returns false when a present argument is not a live entity handle.
bool read_optional_skip_entity(lua_State *state, int index,
                               runtime::Entity *outSkipEntity) noexcept {
  *outSkipEntity = runtime::kInvalidEntity;
  if (lua_isnoneornil(state, index)) {
    return true;
  }
  runtime::Entity skipEntity{};
  if (!read_entity(state, index, &skipEntity)) {
    core::log_message(core::LogLevel::Warning, "scripting",
                      "query skip entity is invalid or stale");
    return false;
  }
  *outSkipEntity = skipEntity;
  return true;
}

// engine.raycast(ox,oy,oz, dx,dy,dz, max_dist [, skip_entity [, mask]])
// skip_entity excludes that entity's colliders and any compound-body
// colliders it owns, as the sweeps do; the mask, after it so existing
// calls keep their meaning, limits hits to those layers.
int lua_engine_raycast(lua_State *state) noexcept {
  if (!runtime_bound()) {
    lua_pushnil(state);
    return 1;
  }
  math::Vec3 origin{};
  math::Vec3 direction{};
  float maxDist = 0.0F;
  runtime::Entity skipEntity = runtime::kInvalidEntity;
  int arg = 1;
  if (!read_vec3_arg(state, &arg, &origin) ||
      !read_vec3_arg(state, &arg, &direction) ||
      !read_finite_number_arg(state, arg, &maxDist) ||
      !read_optional_skip_entity(state, arg + 1, &skipEntity)) {
    lua_pushnil(state);
    return 1;
  }
  std::uint32_t mask = 0xFFFFFFFFU;
  if (!read_optional_layer_mask(state, arg + 2, &mask)) {
    lua_pushnil(state);
    return 1;
  }

  RuntimeRaycastHit hit{};
  if ((runtime_binding().services == nullptr) ||
      (runtime_binding().physicsServices->raycast == nullptr) ||
      !runtime_binding().physicsServices->raycast(
          runtime_binding().world, origin.x, origin.y, origin.z, direction.x,
          direction.y, direction.z, maxDist, &hit, skipEntity, mask)) {
    lua_pushnil(state);
    return 1;
  }
  push_entity_handle(state, hit.entity);
  lua_pushnumber(state, static_cast<lua_Number>(hit.distance));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointX));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointY));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointZ));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalX));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalY));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalZ));
  return 8;
}

// engine.raycast_all(ox,oy,oz, dx,dy,dz, max_dist [, mask [, skip_entity]])
// → table of hits; skip_entity follows the raycast rule.
int lua_engine_raycast_all(lua_State *state) noexcept {
  if (!runtime_bound() ||
      (runtime_binding().physicsServices->raycast_all == nullptr)) {
    lua_newtable(state);
    return 1;
  }
  math::Vec3 origin{};
  math::Vec3 direction{};
  float maxDist = 0.0F;
  int arg = 1;
  if (!read_vec3_arg(state, &arg, &origin) ||
      !read_vec3_arg(state, &arg, &direction) ||
      !read_finite_number_arg(state, arg, &maxDist)) {
    lua_newtable(state);
    return 1;
  }
  std::uint32_t mask = 0xFFFFFFFFU;
  if (!read_optional_layer_mask(state, arg + 1, &mask)) {
    lua_newtable(state);
    return 1;
  }
  runtime::Entity skipEntity = runtime::kInvalidEntity;
  if (!read_optional_skip_entity(state, arg + 2, &skipEntity)) {
    lua_newtable(state);
    return 1;
  }

  constexpr std::size_t kMaxHits = 32U;
  RuntimeRaycastHit hits[kMaxHits]{};
  const std::size_t count = runtime_binding().physicsServices->raycast_all(
      runtime_binding().world, origin.x, origin.y, origin.z, direction.x,
      direction.y, direction.z, maxDist, hits, kMaxHits, mask, skipEntity);

  lua_createtable(state, static_cast<int>(count), 0);
  for (std::size_t i = 0U; i < count; ++i) {
    lua_createtable(state, 0, 8);
    push_entity_handle(state, hits[i].entity);
    lua_setfield(state, -2, "entity");
    lua_pushnumber(state, static_cast<lua_Number>(hits[i].distance));
    lua_setfield(state, -2, "distance");
    lua_pushnumber(state, static_cast<lua_Number>(hits[i].pointX));
    lua_setfield(state, -2, "px");
    lua_pushnumber(state, static_cast<lua_Number>(hits[i].pointY));
    lua_setfield(state, -2, "py");
    lua_pushnumber(state, static_cast<lua_Number>(hits[i].pointZ));
    lua_setfield(state, -2, "pz");
    lua_pushnumber(state, static_cast<lua_Number>(hits[i].normalX));
    lua_setfield(state, -2, "nx");
    lua_pushnumber(state, static_cast<lua_Number>(hits[i].normalY));
    lua_setfield(state, -2, "ny");
    lua_pushnumber(state, static_cast<lua_Number>(hits[i].normalZ));
    lua_setfield(state, -2, "nz");
    lua_rawseti(state, -2, static_cast<int>(i + 1U));
  }
  return 1;
}

// engine.overlap_sphere(cx,cy,cz, radius [, mask]) → table of entity indices
int lua_engine_overlap_sphere(lua_State *state) noexcept {
  if (!runtime_bound() ||
      (runtime_binding().physicsServices->overlap_sphere == nullptr)) {
    lua_newtable(state);
    return 1;
  }
  math::Vec3 center{};
  float radius = 0.0F;
  int arg = 1;
  if (!read_vec3_arg(state, &arg, &center) ||
      !read_finite_number_arg(state, arg, &radius)) {
    lua_newtable(state);
    return 1;
  }
  std::uint32_t mask = 0xFFFFFFFFU;
  if (!read_optional_layer_mask(state, arg + 1, &mask)) {
    lua_newtable(state);
    return 1;
  }

  constexpr std::size_t kMaxResults = 64U;
  runtime::Entity entities[kMaxResults]{};
  const std::size_t count = runtime_binding().physicsServices->overlap_sphere(
      runtime_binding().world, center.x, center.y, center.z, radius, entities,
      kMaxResults, mask);

  lua_createtable(state, static_cast<int>(count), 0);
  for (std::size_t i = 0U; i < count; ++i) {
    push_entity_handle(state, entities[i]);
    lua_rawseti(state, -2, static_cast<int>(i + 1U));
  }
  return 1;
}

// engine.overlap_box(cx,cy,cz, hx,hy,hz [, mask]) → table of entity indices
int lua_engine_overlap_box(lua_State *state) noexcept {
  if (!runtime_bound() ||
      (runtime_binding().physicsServices->overlap_box == nullptr)) {
    lua_newtable(state);
    return 1;
  }
  math::Vec3 center{};
  math::Vec3 halfExtents{};
  int arg = 1;
  if (!read_vec3_arg(state, &arg, &center) ||
      !read_vec3_arg(state, &arg, &halfExtents)) {
    lua_newtable(state);
    return 1;
  }
  std::uint32_t mask = 0xFFFFFFFFU;
  if (!read_optional_layer_mask(state, arg, &mask)) {
    lua_newtable(state);
    return 1;
  }

  constexpr std::size_t kMaxResults = 64U;
  runtime::Entity entities[kMaxResults]{};
  const std::size_t count = runtime_binding().physicsServices->overlap_box(
      runtime_binding().world, center.x, center.y, center.z, halfExtents.x,
      halfExtents.y, halfExtents.z, entities, kMaxResults, mask);

  lua_createtable(state, static_cast<int>(count), 0);
  for (std::size_t i = 0U; i < count; ++i) {
    push_entity_handle(state, entities[i]);
    lua_rawseti(state, -2, static_cast<int>(i + 1U));
  }
  return 1;
}

// engine.sweep_sphere(ox,oy,oz, radius, dx,dy,dz, max_dist
//                     [, mask [, skip_entity]])
// skip_entity excludes that entity's colliders and any compound-body
// colliders it owns from the sweep.
int lua_engine_sweep_sphere(lua_State *state) noexcept {
  if (!runtime_bound() ||
      (runtime_binding().physicsServices->sweep_sphere == nullptr)) {
    lua_pushnil(state);
    return 1;
  }
  math::Vec3 origin{};
  float radius = 0.0F;
  math::Vec3 direction{};
  float maxDist = 0.0F;
  int arg = 1;
  if (!read_vec3_arg(state, &arg, &origin) ||
      !read_finite_number_arg(state, arg++, &radius) ||
      !read_vec3_arg(state, &arg, &direction) ||
      !read_finite_number_arg(state, arg, &maxDist)) {
    lua_pushnil(state);
    return 1;
  }
  std::uint32_t mask = 0xFFFFFFFFU;
  if (!read_optional_layer_mask(state, arg + 1, &mask)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::Entity skipEntity = runtime::kInvalidEntity;
  if (!read_optional_skip_entity(state, arg + 2, &skipEntity)) {
    lua_pushnil(state);
    return 1;
  }

  RuntimeRaycastHit hit{};
  if (!runtime_binding().physicsServices->sweep_sphere(
          runtime_binding().world, origin.x, origin.y, origin.z, radius,
          direction.x, direction.y, direction.z, maxDist, &hit, mask,
          skipEntity)) {
    lua_pushnil(state);
    return 1;
  }
  push_entity_handle(state, hit.entity);
  lua_pushnumber(state, static_cast<lua_Number>(hit.distance));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointX));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointY));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointZ));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalX));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalY));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalZ));
  return 8;
}

// engine.sweep_box(cx,cy,cz, hx,hy,hz, dx,dy,dz, max_dist
//                  [, mask [, skip_entity]])
// skip_entity excludes that entity's colliders and any compound-body
// colliders it owns from the sweep.
int lua_engine_sweep_box(lua_State *state) noexcept {
  if (!runtime_bound() ||
      (runtime_binding().physicsServices->sweep_box == nullptr)) {
    lua_pushnil(state);
    return 1;
  }
  math::Vec3 center{};
  math::Vec3 halfExtents{};
  math::Vec3 direction{};
  float maxDist = 0.0F;
  int arg = 1;
  if (!read_vec3_arg(state, &arg, &center) ||
      !read_vec3_arg(state, &arg, &halfExtents) ||
      !read_vec3_arg(state, &arg, &direction) ||
      !read_finite_number_arg(state, arg, &maxDist)) {
    lua_pushnil(state);
    return 1;
  }
  std::uint32_t mask = 0xFFFFFFFFU;
  if (!read_optional_layer_mask(state, arg + 1, &mask)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::Entity skipEntity = runtime::kInvalidEntity;
  if (!read_optional_skip_entity(state, arg + 2, &skipEntity)) {
    lua_pushnil(state);
    return 1;
  }

  RuntimeRaycastHit hit{};
  if (!runtime_binding().physicsServices->sweep_box(
          runtime_binding().world, center.x, center.y, center.z,
          halfExtents.x, halfExtents.y, halfExtents.z, direction.x,
          direction.y, direction.z, maxDist, &hit, mask, skipEntity)) {
    lua_pushnil(state);
    return 1;
  }
  push_entity_handle(state, hit.entity);
  lua_pushnumber(state, static_cast<lua_Number>(hit.distance));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointX));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointY));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointZ));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalX));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalY));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalZ));
  return 8;
}

// engine.sweep_capsule(ax,ay,az, bx,by,bz, radius, dx,dy,dz, max_dist
//                     [, mask [, skip_entity]])
// a and b are the hemisphere centers; returns what sweep_sphere returns.
int lua_engine_sweep_capsule(lua_State *state) noexcept {
  if (!runtime_bound() ||
      (runtime_binding().physicsServices->sweep_capsule == nullptr)) {
    lua_pushnil(state);
    return 1;
  }
  math::Vec3 pointA{};
  math::Vec3 pointB{};
  float radius = 0.0F;
  math::Vec3 direction{};
  float maxDist = 0.0F;
  int arg = 1;
  if (!read_vec3_arg(state, &arg, &pointA) ||
      !read_vec3_arg(state, &arg, &pointB) ||
      !read_finite_number_arg(state, arg++, &radius) ||
      !read_vec3_arg(state, &arg, &direction) ||
      !read_finite_number_arg(state, arg, &maxDist)) {
    lua_pushnil(state);
    return 1;
  }
  std::uint32_t mask = 0xFFFFFFFFU;
  if (!read_optional_layer_mask(state, arg + 1, &mask)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::Entity skipEntity = runtime::kInvalidEntity;
  if (!read_optional_skip_entity(state, arg + 2, &skipEntity)) {
    lua_pushnil(state);
    return 1;
  }

  RuntimeRaycastHit hit{};
  if (!runtime_binding().physicsServices->sweep_capsule(
          runtime_binding().world, pointA.x, pointA.y, pointA.z, pointB.x,
          pointB.y, pointB.z, radius, direction.x, direction.y, direction.z,
          maxDist, &hit, mask, skipEntity)) {
    lua_pushnil(state);
    return 1;
  }
  push_entity_handle(state, hit.entity);
  lua_pushnumber(state, static_cast<lua_Number>(hit.distance));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointX));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointY));
  lua_pushnumber(state, static_cast<lua_Number>(hit.pointZ));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalX));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalY));
  lua_pushnumber(state, static_cast<lua_Number>(hit.normalZ));
  return 8;
}

/// The engine-table functions this module registers.
constexpr ScriptFunction kPhysicsQueryFunctions[] = {
    {"raycast", &lua_engine_raycast,
     "fun(...: number|vec3|Entity): Entity?, number?, number?, number?, "
     "number?, number?, number?, number?"},
    {"raycast_all", &lua_engine_raycast_all,
     "fun(...: number|vec3|Entity): table?"},
    {"overlap_sphere", &lua_engine_overlap_sphere,
     "fun(...: number|vec3): Entity[]?"},
    {"overlap_box", &lua_engine_overlap_box,
     "fun(...: number|vec3): Entity[]?"},
    {"sweep_sphere", &lua_engine_sweep_sphere,
     "fun(...: number|vec3|Entity): Entity?, number?, number?, number?, "
     "number?, number?, number?, number?"},
    {"sweep_box", &lua_engine_sweep_box,
     "fun(...: number|vec3|Entity): Entity?, number?, number?, number?, "
     "number?, number?, number?, number?"},
    {"sweep_capsule", &lua_engine_sweep_capsule,
     "fun(...: number|vec3|Entity): Entity?, number?, number?, number?, "
     "number?, number?, number?, number?"},
};

} // namespace

void register_physics_query_bindings(lua_State *state) noexcept {
  register_script_functions(state, kPhysicsQueryFunctions);
}

} // namespace engine::scripting

// Implements the physics Lua bindings of colliders, materials, layers,
// character controllers, gravity and joints. The scene queries are in
// physics_query_bindings.cpp.

#include "physics_bindings.h"
#include "physics_query_bindings.h"
#include "script_function.h"

#include "binding_util.h"
#include "deferred_mutations.h"
#include "entity_handle.h"
#include "lua_state.h"
#include "reload_transaction.h"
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
#include "engine/scripting/services/physics_services.h"

namespace engine::scripting {

namespace {

/// One captured pre-lock inverse inertia with its provenance,
/// generation-checked.
struct LockRotationCapture final {
  core::Entity owner = core::kInvalidEntity;
  math::Vec3 inverseInertia = math::default_inverse_inertia();
  bool inertiaAuthored = false;
};

constexpr std::size_t kMaxLockCaptures = ENGINE_MAX_ENTITIES + 1U;
LockRotationCapture g_lockRotationCaptures[kMaxLockCaptures]{};

// engine.add_capsule_collider(entity, half_height, radius) → bool
int lua_engine_add_capsule_collider(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  float halfHeight = 0.0F;
  float radius = 0.0F;
  if (!read_finite_number_arg(state, 2, &halfHeight) ||
      !read_finite_number_arg(state, 3, &radius)) {
    lua_pushboolean(state, 0);
    return 1;
  }

  runtime::Collider collider{};
  collider.shape = runtime::ColliderShape::Capsule;
  collider.halfExtents = math::Vec3(radius, halfHeight, radius);

  const bool ok = apply_or_queue_component(entity, collider);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

int lua_engine_add_collider(lua_State *state) noexcept {
  runtime::Entity entity{};
  math::Vec3 halfExtents{};
  int vectorArg = 2;
  if (!read_entity(state, 1, &entity) ||
      !read_vec3_arg(state, &vectorArg, &halfExtents)) {
    lua_pushboolean(state, 0);
    return 1;
  }

  runtime::Collider collider{};
  collider.halfExtents = halfExtents;

  const bool ok = apply_or_queue_component(entity, collider);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

int lua_engine_set_restitution(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  float value = 0.0F;
  if (!read_finite_number_arg(state, 2, &value)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushboolean(state, 0);
    return 1;
  }

  collider.restitution = value;
  const bool ok = apply_or_queue_component(entity, collider);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

int lua_engine_set_friction(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  float staticF = 0.0F;
  float dynamicF = 0.0F;
  if (!read_finite_number_arg(state, 2, &staticF) ||
      !read_finite_number_arg(state, 3, &dynamicF)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushboolean(state, 0);
    return 1;
  }

  collider.staticFriction = staticF;
  collider.dynamicFriction = dynamicF;
  const bool ok = apply_or_queue_component(entity, collider);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// engine.set_lock_rotation(entity, locked) → bool
// Freezes the body's rotational response, capturing its inverse inertia;
// unlock restores exactly the captured value.
// Without a capture, unlock of a locked body falls back to the 1.0 default
// (pre-capture legacy) and unlock of an unlocked body leaves it unchanged.
int lua_engine_set_lock_rotation(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity) || !lua_isboolean(state, 2)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const bool locked = lua_toboolean(state, 2) != 0;

  runtime::RigidBody rigidBody{};
  if (!latest_component(entity, &rigidBody)) {
    core::log_message(core::LogLevel::Warning, "scripting",
                      "set_lock_rotation requires an existing RigidBody");
    lua_pushboolean(state, 0);
    return 1;
  }
  if (entity.index >= kMaxLockCaptures) {
    lua_pushboolean(state, 0);
    return 1;
  }
  LockRotationCapture &capture = g_lockRotationCaptures[entity.index];
  if (locked) {
    if (math::has_rotational_dof(rigidBody.inverseInertia)) {
      capture.owner = entity;
      capture.inverseInertia = rigidBody.inverseInertia;
      capture.inertiaAuthored = rigidBody.inertiaAuthored;
    }
    // A lock is an authored tensor: the derivation must not undo it.
    rigidBody.inverseInertia = math::Vec3(0.0F, 0.0F, 0.0F);
    rigidBody.inertiaAuthored = true;
    rigidBody.angularVelocity = math::Vec3(0.0F, 0.0F, 0.0F);
  } else if (capture.owner == entity) {
    rigidBody.inverseInertia = capture.inverseInertia;
    rigidBody.inertiaAuthored = capture.inertiaAuthored;
    capture = LockRotationCapture{};
  } else if (!math::has_rotational_dof(rigidBody.inverseInertia)) {
    // Nothing to restore: hand the body back to the derivation.
    rigidBody.inertiaAuthored = false;
  }

  const bool ok = apply_or_queue_component(entity, rigidBody);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// engine.create_physics_material(static_friction, dynamic_friction,
//                                restitution, density) → table
int lua_engine_create_physics_material(lua_State *state) noexcept {
  // Validated as finite floats (the precision the collider stores), but
  // the table keeps the caller's own numbers so a script reading them back
  // sees exactly what it passed.
  float validated = 0.0F;
  float density = 1.0F;
  if (!read_finite_number_arg(state, 1, &validated) ||
      !read_finite_number_arg(state, 2, &validated) ||
      !read_finite_number_arg(state, 3, &validated) ||
      !read_optional_finite_number_arg(state, 4, 1.0F, &density)) {
    lua_pushnil(state);
    return 1;
  }
  lua_createtable(state, 0, 4);
  lua_pushvalue(state, 1);
  lua_setfield(state, -2, "static_friction");
  lua_pushvalue(state, 2);
  lua_setfield(state, -2, "dynamic_friction");
  lua_pushvalue(state, 3);
  lua_setfield(state, -2, "restitution");
  lua_pushnumber(state, static_cast<lua_Number>(density));
  lua_setfield(state, -2, "density");
  return 1;
}

/// Reads one optional material-table field into `outValue`: an absent
/// field leaves it untouched, a present field must be a finite number.
bool read_material_field(lua_State *state, int tableIndex, const char *name,
                         float *outValue) noexcept {
  lua_getfield(state, tableIndex, name);
  const bool ok = lua_isnil(state, -1) ||
                  read_finite_number_arg(state, -1, outValue);
  lua_pop(state, 1);
  return ok;
}

// engine.set_collider_material(entity, material_table) → bool
int lua_engine_set_collider_material(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  if (!lua_istable(state, 2)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushboolean(state, 0);
    return 1;
  }

  if (!read_material_field(state, 2, "static_friction",
                           &collider.staticFriction) ||
      !read_material_field(state, 2, "dynamic_friction",
                           &collider.dynamicFriction) ||
      !read_material_field(state, 2, "restitution", &collider.restitution) ||
      !read_material_field(state, 2, "density", &collider.density)) {
    lua_pushboolean(state, 0);
    return 1;
  }

  const bool ok = apply_or_queue_component(entity, collider);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// engine.set_collision_layer(entity, layer_bits) → bool
int lua_engine_set_collision_layer(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  std::uint32_t bits = 0U;
  if (!read_layer_bits(state, 2, "collision layer", &bits)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  collider.collisionLayer = bits;
  const bool ok = apply_or_queue_component(entity, collider);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// engine.set_collision_mask(entity, mask_bits) → bool
int lua_engine_set_collision_mask(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  std::uint32_t bits = 0U;
  if (!read_layer_bits(state, 2, "collision mask", &bits)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  collider.collisionMask = bits;
  const bool ok = apply_or_queue_component(entity, collider);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// engine.get_collision_layer(entity) → layer bits, or nil without a
// collider.
int lua_engine_get_collision_layer(lua_State *state) noexcept {
  runtime::Entity entity{};
  runtime::Collider collider{};
  if (!read_entity(state, 1, &entity) || !latest_component(entity, &collider)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushinteger(state, static_cast<lua_Integer>(collider.collisionLayer));
  return 1;
}

// engine.get_collision_mask(entity) → mask bits, or nil without a collider.
int lua_engine_get_collision_mask(lua_State *state) noexcept {
  runtime::Entity entity{};
  runtime::Collider collider{};
  if (!read_entity(state, 1, &entity) || !latest_component(entity, &collider)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushinteger(state, static_cast<lua_Integer>(collider.collisionMask));
  return 1;
}

/// The bit of the project layer named by the string at `index`, or -1
/// when it is not a string or names no layer; the caller raises.
int project_layer_bit(lua_State *state, int index) noexcept {
  if ((lua_type(state, index) != LUA_TSTRING) || !runtime_bound() ||
      (runtime_binding().physicsServices->collision_layer_bit == nullptr)) {
    return -1;
  }
  return runtime_binding().physicsServices->collision_layer_bit(
      lua_tostring(state, index));
}

// engine.layer_mask(name, ...) → the mask with each named layer's bit set,
// as Unity's LayerMask.GetMask. An unknown name is a Lua error: a nil mask
// would mean every layer to a query, so it must never stand in for a typo.
int lua_engine_layer_mask(lua_State *state) noexcept {
  const int count = lua_gettop(state);
  if (count == 0) {
    return luaL_error(state, "layer_mask expects at least one layer name");
  }
  std::uint32_t mask = 0U;
  for (int i = 1; i <= count; ++i) {
    const int bit = project_layer_bit(state, i);
    if (bit < 0) {
      return luaL_error(
          state, "layer_mask: argument %d is not a project layer name", i);
    }
    mask |= (1U << static_cast<std::uint32_t>(bit));
  }
  lua_pushinteger(state, static_cast<lua_Integer>(mask));
  return 1;
}

// engine.layer_bit(name) → the layer's bit index (0-31), as Unity's
// LayerMask.NameToLayer; an unknown name is a Lua error.
int lua_engine_layer_bit(lua_State *state) noexcept {
  const int bit = project_layer_bit(state, 1);
  if (bit < 0) {
    return luaL_error(state, "layer_bit: not a project layer name");
  }
  lua_pushinteger(state, static_cast<lua_Integer>(bit));
  return 1;
}

// engine.layer_name(bit) → the layer's name, or nil when it is unnamed.
int lua_engine_layer_name(lua_State *state) noexcept {
  int isInteger = 0;
  const lua_Integer bit = lua_tointegerx(state, 1, &isInteger);
  char name[64] = {};
  if ((isInteger == 0) || (bit < 0) || (bit > 31) || !runtime_bound() ||
      (runtime_binding().physicsServices->collision_layer_name == nullptr) ||
      !runtime_binding().physicsServices->collision_layer_name(
          static_cast<std::uint32_t>(bit), name, sizeof(name))) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushstring(state, name);
  return 1;
}

// engine.add_character_controller(entity [, slope_limit [, step_offset
// [, skin_width]]]) → bool: adds a character controller, or changes the
// one the entity has, keeping any setting left out. A setting out of its
// range refuses the call with a Warning.
int lua_engine_add_character_controller(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!runtime_bound() || !read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  math::CharacterControllerComponent controller{};
  static_cast<void>(latest_component(entity, &controller));
  if (!read_optional_finite_number_arg(state, 2, controller.slopeLimit,
                                       &controller.slopeLimit) ||
      !read_optional_finite_number_arg(state, 3, controller.stepOffset,
                                       &controller.stepOffset) ||
      !read_optional_finite_number_arg(state, 4, controller.skinWidth,
                                       &controller.skinWidth) ||
      !math::character_controller_is_valid(controller)) {
    core::log_message(core::LogLevel::Warning, "scripting",
                      "add_character_controller: slope limit 0-89, step "
                      "offset 0-10 and skin width 0.001-1 are the ranges");
    lua_pushboolean(state, 0);
    return 1;
  }
  lua_pushboolean(
      state, apply_or_queue_component(entity, controller) ? 1 : 0);
  return 1;
}

// engine.get_character_controller(entity) → slope_limit, step_offset,
// skin_width, or nil without one.
int lua_engine_get_character_controller(lua_State *state) noexcept {
  runtime::Entity entity{};
  math::CharacterControllerComponent controller{};
  if (!runtime_bound() || !read_entity(state, 1, &entity) ||
      !latest_component(entity, &controller)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushnumber(state, static_cast<lua_Number>(controller.slopeLimit));
  lua_pushnumber(state, static_cast<lua_Number>(controller.stepOffset));
  lua_pushnumber(state, static_cast<lua_Number>(controller.skinWidth));
  return 3;
}

// engine.remove_character_controller(entity) → bool
int lua_engine_remove_character_controller(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!runtime_bound() || !read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  const bool removed = apply_or_queue_remove_component<
      runtime::CharacterControllerComponent>(entity);
  lua_pushboolean(state, removed ? 1 : 0);
  return 1;
}

// engine.move_character(entity, dx, dy, dz) → grounded, collisions, ground:
// moves the character at once (Unity's CharacterController.Move), sliding
// along what it meets. `collisions` holds engine.COLLIDED_BELOW, _SIDES and
// _ABOVE bits; `ground` is what it stands on, or nil. Nil, with a Warning
// naming why, when it cannot move: a move is never queued, since a script
// reads where it went straight back.
int lua_engine_move_character(lua_State *state) noexcept {
  runtime::Entity entity{};
  math::Vec3 displacement{};
  int vectorArg = 2;
  if (!runtime_bound() || !read_entity(state, 1, &entity) ||
      !read_vec3_arg(state, &vectorArg, &displacement)) {
    lua_pushnil(state);
    return 1;
  }
  if (!can_apply_mutations_now()) {
    core::log_message(core::LogLevel::Warning, "scripting",
                      "move_character runs only from a script hook, while "
                      "the world takes changes");
    lua_pushnil(state);
    return 1;
  }
  RuntimeCharacterMove result{};
  if ((runtime_binding().physicsServices->move_character_op == nullptr) ||
      !runtime_binding().physicsServices->move_character_op(
          runtime_binding().world, entity, displacement.x, displacement.y,
          displacement.z, &result)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushboolean(state, result.grounded ? 1 : 0);
  lua_pushinteger(state, static_cast<lua_Integer>(result.flags));
  if (result.grounded) {
    push_entity_handle(state, result.ground);
  } else {
    lua_pushnil(state);
  }
  return 3;
}

// engine.is_grounded(entity) → bool: whether the character's last move
// ended on walkable ground.
int lua_engine_is_grounded(lua_State *state) noexcept {
  runtime::Entity entity{};
  math::CharacterControllerComponent controller{};
  lua_pushboolean(state, (runtime_bound() && read_entity(state, 1, &entity) &&
                          latest_component(entity, &controller) &&
                          controller.grounded)
                             ? 1
                             : 0);
  return 1;
}

// engine.set_trigger(entity, is_trigger) → bool: makes the entity's
// collider a trigger (true) or a solid collider (false).
int lua_engine_set_trigger(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  if (!lua_isboolean(state, 2)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  collider.isTrigger = lua_toboolean(state, 2) != 0;
  const bool ok = apply_or_queue_component(entity, collider);
  lua_pushboolean(state, ok ? 1 : 0);
  return 1;
}

// engine.is_trigger(entity) → bool, or nil when it has no collider.
int lua_engine_is_trigger(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushboolean(state, collider.isTrigger ? 1 : 0);
  return 1;
}

// engine.set_gravity([x [, y [, z]]]); an omitted component is zero, a
// present one must be a finite number or the whole call is rejected.
int lua_engine_set_gravity(lua_State *state) noexcept {
  math::Vec3 gravity{};
  int arg = 1;
  if (!read_optional_vec3_arg(state, &arg, math::Vec3(0.0F, 0.0F, 0.0F),
                              &gravity)) {
    core::log_message(core::LogLevel::Warning, "scripting",
                      "set_gravity rejected: components must be finite "
                      "numbers; gravity unchanged");
    return 0;
  }
  if ((runtime_binding().services != nullptr) &&
      (runtime_binding().physicsServices->set_gravity != nullptr) &&
      !reload_refuses("set_gravity")) {
    runtime_binding().physicsServices->set_gravity(runtime_binding().world,
                                            gravity.x, gravity.y, gravity.z);
  }
  return 0;
}

int lua_engine_get_gravity(lua_State *state) noexcept {
  float x = 0.0F;
  float y = 0.0F;
  float z = 0.0F;
  if ((runtime_binding().services == nullptr) || (runtime_binding().physicsServices->get_gravity == nullptr) ||
      !runtime_binding().physicsServices->get_gravity(runtime_binding().world, &x, &y, &z)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushnumber(state, static_cast<lua_Number>(x));
  lua_pushnumber(state, static_cast<lua_Number>(y));
  lua_pushnumber(state, static_cast<lua_Number>(z));
  return 3;
}

/// Pushes a joint constructor result: nil for the unified 0 failure
/// sentinel, the id otherwise. A joint added under a hot reload is
/// recorded so a failed reload removes it again.
int push_joint_result(lua_State *state, std::uint32_t id) noexcept {
  if (id == 0U) {
    lua_pushnil(state);
  } else {
    reload_note_joint_created(id);
    lua_pushinteger(state, static_cast<lua_Integer>(id));
  }
  return 1;
}

/// Pushes the nil-on-failure result the joint constructors settled on:
/// true on success, nil (not false) so a stale id, an
/// unbound service, or a rejected write are all indistinguishable failures
/// from the caller's perspective, same as a failed constructor.
int push_joint_mutation_result(lua_State *state, bool ok) noexcept {
  if (ok) {
    lua_pushboolean(state, 1);
  } else {
    lua_pushnil(state);
  }
  return 1;
}

// engine.add_distance_joint(entityA, entityB [, distance]) → joint_id | nil
int lua_engine_add_distance_joint(lua_State *state) noexcept {
  runtime::Entity entityA{};
  runtime::Entity entityB{};
  if (!read_entity(state, 1, &entityA) || !read_entity(state, 2, &entityB) ||
      (runtime_binding().services == nullptr) || (runtime_binding().physicsServices->add_distance_joint == nullptr)) {
    lua_pushnil(state);
    return 1;
  }
  float dist = 1.0F;
  if (!read_optional_finite_number_arg(state, 3, 1.0F, &dist)) {
    lua_pushnil(state);
    return 1;
  }
  if (reload_staging(ReloadEffect::JointCreate) == ReloadStaging::Refused) {
    lua_pushnil(state);
    return 1;
  }
  const std::uint32_t id = runtime_binding().physicsServices->add_distance_joint(
      runtime_binding().world, entityA, entityB, dist);
  return push_joint_result(state, id);
}

// engine.remove_joint(jointId) → true | nil
int lua_engine_remove_joint(lua_State *state) noexcept {
  if (!lua_isnumber(state, 1) || (runtime_binding().services == nullptr) ||
      (runtime_binding().physicsServices->remove_joint == nullptr) ||
      reload_refuses("remove_joint")) {
    lua_pushnil(state);
    return 1;
  }
  const bool ok = runtime_binding().physicsServices->remove_joint(
      runtime_binding().world, static_cast<std::uint32_t>(lua_tointeger(state, 1)));
  return push_joint_mutation_result(state, ok);
}

// engine.add_hinge_joint(entityA, entityB, pivotX, pivotY, pivotZ, axisX,
// axisY, axisZ) → joint_id | nil
int lua_engine_add_hinge_joint(lua_State *state) noexcept {
  runtime::Entity entityA{};
  runtime::Entity entityB{};
  if (!read_entity(state, 1, &entityA) || !read_entity(state, 2, &entityB) ||
      (runtime_binding().services == nullptr) || (runtime_binding().physicsServices->add_hinge_joint == nullptr)) {
    lua_pushnil(state);
    return 1;
  }
  math::Vec3 pivot{};
  math::Vec3 axis{};
  int arg = 3;
  if (!read_optional_vec3_arg(state, &arg, math::Vec3(0.0F, 0.0F, 0.0F),
                              &pivot) ||
      !read_optional_vec3_arg(state, &arg, math::Vec3(0.0F, 1.0F, 0.0F),
                              &axis)) {
    lua_pushnil(state);
    return 1;
  }
  if (reload_staging(ReloadEffect::JointCreate) == ReloadStaging::Refused) {
    lua_pushnil(state);
    return 1;
  }
  const std::uint32_t id = runtime_binding().physicsServices->add_hinge_joint(
      runtime_binding().world, entityA, entityB, pivot.x, pivot.y, pivot.z,
      axis.x, axis.y, axis.z);
  return push_joint_result(state, id);
}

// engine.add_ball_socket_joint(entityA, entityB, pivotX, pivotY, pivotZ)
// → joint_id | nil
int lua_engine_add_ball_socket_joint(lua_State *state) noexcept {
  runtime::Entity entityA{};
  runtime::Entity entityB{};
  if (!read_entity(state, 1, &entityA) || !read_entity(state, 2, &entityB) ||
      (runtime_binding().services == nullptr) ||
      (runtime_binding().physicsServices->add_ball_socket_joint == nullptr)) {
    lua_pushnil(state);
    return 1;
  }
  math::Vec3 pivot{};
  int arg = 3;
  if (!read_optional_vec3_arg(state, &arg, math::Vec3(0.0F, 0.0F, 0.0F),
                              &pivot)) {
    lua_pushnil(state);
    return 1;
  }
  if (reload_staging(ReloadEffect::JointCreate) == ReloadStaging::Refused) {
    lua_pushnil(state);
    return 1;
  }
  const std::uint32_t id = runtime_binding().physicsServices->add_ball_socket_joint(
      runtime_binding().world, entityA, entityB, pivot.x, pivot.y, pivot.z);
  return push_joint_result(state, id);
}

// engine.add_slider_joint(entityA, entityB, axisX, axisY, axisZ)
// → joint_id | nil
int lua_engine_add_slider_joint(lua_State *state) noexcept {
  runtime::Entity entityA{};
  runtime::Entity entityB{};
  if (!read_entity(state, 1, &entityA) || !read_entity(state, 2, &entityB) ||
      (runtime_binding().services == nullptr) || (runtime_binding().physicsServices->add_slider_joint == nullptr)) {
    lua_pushnil(state);
    return 1;
  }
  math::Vec3 axis{};
  int arg = 3;
  if (!read_optional_vec3_arg(state, &arg, math::Vec3(1.0F, 0.0F, 0.0F),
                              &axis)) {
    lua_pushnil(state);
    return 1;
  }
  if (reload_staging(ReloadEffect::JointCreate) == ReloadStaging::Refused) {
    lua_pushnil(state);
    return 1;
  }
  const std::uint32_t id = runtime_binding().physicsServices->add_slider_joint(
      runtime_binding().world, entityA, entityB, axis.x, axis.y, axis.z);
  return push_joint_result(state, id);
}

// engine.add_spring_joint(entityA, entityB, restLength, stiffness, damping)
// → joint_id | nil
int lua_engine_add_spring_joint(lua_State *state) noexcept {
  runtime::Entity entityA{};
  runtime::Entity entityB{};
  if (!read_entity(state, 1, &entityA) || !read_entity(state, 2, &entityB) ||
      (runtime_binding().services == nullptr) || (runtime_binding().physicsServices->add_spring_joint == nullptr)) {
    lua_pushnil(state);
    return 1;
  }
  float rest = 1.0F;
  float stiff = 100.0F;
  float damp = 1.0F;
  if (!read_optional_finite_number_arg(state, 3, 1.0F, &rest) ||
      !read_optional_finite_number_arg(state, 4, 100.0F, &stiff) ||
      !read_optional_finite_number_arg(state, 5, 1.0F, &damp)) {
    lua_pushnil(state);
    return 1;
  }
  if (reload_staging(ReloadEffect::JointCreate) == ReloadStaging::Refused) {
    lua_pushnil(state);
    return 1;
  }
  const std::uint32_t id = runtime_binding().physicsServices->add_spring_joint(
      runtime_binding().world, entityA, entityB, rest, stiff, damp);
  return push_joint_result(state, id);
}

// engine.add_fixed_joint(entityA, entityB) → joint_id | nil
int lua_engine_add_fixed_joint(lua_State *state) noexcept {
  runtime::Entity entityA{};
  runtime::Entity entityB{};
  if (!read_entity(state, 1, &entityA) || !read_entity(state, 2, &entityB) ||
      (runtime_binding().services == nullptr) || (runtime_binding().physicsServices->add_fixed_joint == nullptr)) {
    lua_pushnil(state);
    return 1;
  }
  if (reload_staging(ReloadEffect::JointCreate) == ReloadStaging::Refused) {
    lua_pushnil(state);
    return 1;
  }
  const std::uint32_t id =
      runtime_binding().physicsServices->add_fixed_joint(runtime_binding().world, entityA, entityB);
  return push_joint_result(state, id);
}

// engine.set_joint_limits(jointId, minLimit, maxLimit) → true | nil
int lua_engine_set_joint_limits(lua_State *state) noexcept {
  if (!lua_isnumber(state, 1) || (runtime_binding().services == nullptr) ||
      (runtime_binding().physicsServices->set_joint_limits == nullptr) ||
      reload_refuses("set_joint_limits")) {
    lua_pushnil(state);
    return 1;
  }
  const auto id = static_cast<std::uint32_t>(lua_tointeger(state, 1));
  float minL = 0.0F;
  float maxL = 0.0F;
  if (!read_optional_finite_number_arg(state, 2, 0.0F, &minL) ||
      !read_optional_finite_number_arg(state, 3, 0.0F, &maxL)) {
    lua_pushnil(state);
    return 1;
  }
  const bool ok = runtime_binding().physicsServices->set_joint_limits(
      runtime_binding().world, id, minL, maxL);
  return push_joint_mutation_result(state, ok);
}

// get_half_extents/get_restitution/get_friction read through any
// same-frame queued collider write instead of only the committed snapshot.
int lua_engine_get_half_extents(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushnumber(state, static_cast<lua_Number>(collider.halfExtents.x));
  lua_pushnumber(state, static_cast<lua_Number>(collider.halfExtents.y));
  lua_pushnumber(state, static_cast<lua_Number>(collider.halfExtents.z));
  return 3;
}

int lua_engine_set_half_extents(lua_State *state) noexcept {
  runtime::Entity entity{};
  math::Vec3 halfExtents{};
  int vectorArg = 2;
  if (!read_entity(state, 1, &entity) ||
      !read_vec3_arg(state, &vectorArg, &halfExtents)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushboolean(state, 0);
    return 1;
  }
  collider.halfExtents = halfExtents;
  lua_pushboolean(state, apply_or_queue_component(entity, collider) ? 1 : 0);
  return 1;
}

int lua_engine_get_restitution(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushnumber(state, static_cast<lua_Number>(collider.restitution));
  return 1;
}

int lua_engine_get_friction(lua_State *state) noexcept {
  runtime::Entity entity{};
  if (!read_entity(state, 1, &entity)) {
    lua_pushnil(state);
    return 1;
  }
  runtime::Collider collider{};
  if (!latest_component(entity, &collider)) {
    lua_pushnil(state);
    return 1;
  }
  lua_pushnumber(state, static_cast<lua_Number>(collider.staticFriction));
  lua_pushnumber(state, static_cast<lua_Number>(collider.dynamicFriction));
  return 2;
}

// --- MeshComponent: material getters/setters ---

} // namespace

void clear_lock_rotation_captures() noexcept {
  for (LockRotationCapture &capture : g_lockRotationCaptures) {
    capture = LockRotationCapture{};
  }
}

/// Registers this module's engine-table bindings; expects the table at the
/// top of the Lua stack.
namespace {

/// The engine-table functions this module registers.
constexpr ScriptFunction kPhysicsFunctions[] = {
    {"add_collider", &lua_engine_add_collider,
     "fun(entity: Entity, x: number|vec3, y?: number, z?: number): boolean"},
    {"add_capsule_collider", &lua_engine_add_capsule_collider,
     "fun(entity: Entity, half_height: number, radius: number): boolean"},
    {"set_restitution", &lua_engine_set_restitution,
     "fun(entity: Entity, restitution: number): boolean"},
    {"set_lock_rotation", &lua_engine_set_lock_rotation,
     "fun(entity: Entity, locked: boolean): boolean"},
    {"set_friction", &lua_engine_set_friction,
     "fun(entity: Entity, static_friction: number, dynamic_friction: number): "
     "boolean"},
    {"create_physics_material", &lua_engine_create_physics_material,
     "fun(static_friction: number, dynamic_friction: number, restitution: "
     "number, density?: number): table?"},
    {"set_collider_material", &lua_engine_set_collider_material,
     "fun(entity: Entity, material: table): boolean"},
    {"set_collision_layer", &lua_engine_set_collision_layer,
     "fun(entity: Entity, layer: integer): boolean"},
    {"set_collision_mask", &lua_engine_set_collision_mask,
     "fun(entity: Entity, mask: integer): boolean"},
    {"get_collision_layer", &lua_engine_get_collision_layer,
     "fun(entity: Entity): integer?"},
    {"get_collision_mask", &lua_engine_get_collision_mask,
     "fun(entity: Entity): integer?"},
    {"layer_mask", &lua_engine_layer_mask, "fun(...: string): integer"},
    {"layer_bit", &lua_engine_layer_bit, "fun(name: string): integer?"},
    {"layer_name", &lua_engine_layer_name, "fun(bit: integer): string?"},
    {"set_trigger", &lua_engine_set_trigger,
     "fun(entity: Entity, is_trigger: boolean): boolean"},
    {"is_trigger", &lua_engine_is_trigger, "fun(entity: Entity): boolean?"},
    {"add_character_controller", &lua_engine_add_character_controller,
     "fun(entity: Entity, slope_limit?: number, step_offset?: number, "
     "skin_width?: number): boolean"},
    {"get_character_controller", &lua_engine_get_character_controller,
     "fun(entity: Entity): number?, number?, number?"},
    {"remove_character_controller", &lua_engine_remove_character_controller,

     "fun(entity: Entity): boolean"},
    {"move_character", &lua_engine_move_character,
     "fun(entity: Entity, x: number|vec3, y?: number, z?: number): boolean?, "
     "integer?, Entity?"},
    {"is_grounded", &lua_engine_is_grounded, "fun(entity: Entity): boolean"},
    {"set_gravity", &lua_engine_set_gravity,
     "fun(x?: number|vec3, y?: number, z?: number)"},
    {"get_gravity", &lua_engine_get_gravity,
     "fun(): number?, number?, number?"},
    {"add_distance_joint", &lua_engine_add_distance_joint,
     "fun(a: Entity, b: Entity, distance?: number): integer?"},
    {"add_hinge_joint", &lua_engine_add_hinge_joint,
     "fun(a: Entity, b: Entity, ...: number|vec3): integer?"},
    {"add_ball_socket_joint", &lua_engine_add_ball_socket_joint,
     "fun(a: Entity, b: Entity, ...: number|vec3): integer?"},
    {"add_slider_joint", &lua_engine_add_slider_joint,
     "fun(a: Entity, b: Entity, ...: number|vec3): integer?"},
    {"add_spring_joint", &lua_engine_add_spring_joint,
     "fun(a: Entity, b: Entity, rest_length?: number, stiffness?: number, "
     "damping?: number): integer?"},
    {"add_fixed_joint", &lua_engine_add_fixed_joint,
     "fun(a: Entity, b: Entity): integer?"},
    {"set_joint_limits", &lua_engine_set_joint_limits,
     "fun(joint: integer, min_limit?: number, max_limit?: number): boolean?"},
    {"remove_joint", &lua_engine_remove_joint, "fun(joint: integer): boolean?"},
    {"get_half_extents", &lua_engine_get_half_extents,
     "fun(entity: Entity): number?, number?, number?"},
    {"set_half_extents", &lua_engine_set_half_extents,
     "fun(entity: Entity, x: number|vec3, y?: number, z?: number): boolean"},
    {"get_restitution", &lua_engine_get_restitution,
     "fun(entity: Entity): number?"},
    {"get_friction", &lua_engine_get_friction,
     "fun(entity: Entity): number?, number?"},
};

} // namespace

void register_physics_bindings(lua_State *state) noexcept {
  register_script_functions(state, kPhysicsFunctions);
  register_physics_query_bindings(state);
  // The kCharacterCollided* bits move_character reports.
  lua_pushinteger(state, 1);
  lua_setfield(state, -2, "COLLIDED_BELOW");
  lua_pushinteger(state, 2);
  lua_setfield(state, -2, "COLLIDED_SIDES");
  lua_pushinteger(state, 4);
  lua_setfield(state, -2, "COLLIDED_ABOVE");
}

} // namespace engine::scripting

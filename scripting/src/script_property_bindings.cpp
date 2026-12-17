// Implements engine.get_property: a script reads one of its declared
// properties for an entity, getting the entity's own value when it has one
// and the script's default otherwise; a vec3 reads as an engine.vec3 and a
// color as a { r, g, b, a } table. The default and the declared type
// come from the module's `properties` table as Lua evaluated it, the same
// literal the editor's static scan reads.

#include "script_property_bindings.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "component_view_bindings.h"
#include "engine/core/hash.h"
#include "engine/core/logging.h"
#include "engine/scripting/services/asset_services.h"
#include "engine/scripting/services/world_services.h"
#include "entity_handle.h"
#include "entity_script_bindings.h"
#include "lua_math_values.h"
#include "lua_state.h"
#include "runtime_binding.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

namespace engine::scripting {
namespace {

using math::ScriptPropertyType;

constexpr const char *kLogChannel = "script";

/// Problems already reported, by a hash of script path, property name and
/// kind, so a read in on_tick says what is wrong once, not every frame.
constexpr std::size_t kMaxReportedProblems = 64U;
std::uint64_t g_reported[kMaxReportedProblems] = {};
std::size_t g_reportedCount = 0U;

/// Folds `text` into a running FNV-1a hash.
std::uint64_t hash_append(std::uint64_t hash, const char *text) noexcept {
  for (const char *c = text; *c != '\0'; ++c) {
    hash = core::fnv1a_64_append(hash, static_cast<std::uint8_t>(*c));
  }
  return hash;
}

/// Logs a Warning once per script, property and kind of problem.
void report_once(const char *path, const char *name, const char *kind,
                 const char *message) noexcept {
  // The separator keeps "ab"+"c" and "a"+"bc" apart.
  std::uint64_t key = core::fnv1a_64(path);
  key = hash_append(core::fnv1a_64_append(key, 0U), name);
  key = hash_append(core::fnv1a_64_append(key, 0U), kind);
  for (std::size_t i = 0U; i < g_reportedCount; ++i) {
    if (g_reported[i] == key) {
      return;
    }
  }
  if (g_reportedCount < kMaxReportedProblems) {
    g_reported[g_reportedCount++] = key;
  }
  char text[512] = {};
  std::snprintf(text, sizeof(text), "%s: property '%s' %s", path, name,
                message);
  core::log_message(core::LogLevel::Warning, kLogChannel, text);
}

/// The type a declared default value has in Lua, or false when it is not
/// one a property holds.
bool lua_value_type(lua_State *state, int index,
                    ScriptPropertyType *out) noexcept {
  switch (lua_type(state, index)) {
  case LUA_TBOOLEAN:
    *out = ScriptPropertyType::Bool;
    return true;
  case LUA_TNUMBER:
    *out = (lua_isinteger(state, index) != 0) ? ScriptPropertyType::Integer
                                              : ScriptPropertyType::Float;
    return true;
  case LUA_TSTRING:
    *out = ScriptPropertyType::String;
    return true;
  default:
    return false;
  }
}

bool type_from_name(const char *name, ScriptPropertyType *out) noexcept {
  static constexpr struct {
    const char *name;
    ScriptPropertyType type;
  } kTypes[] = {{"bool", ScriptPropertyType::Bool},
                {"integer", ScriptPropertyType::Integer},
                {"float", ScriptPropertyType::Float},
                {"string", ScriptPropertyType::String},
                {"vec3", ScriptPropertyType::Vec3},
                {"color", ScriptPropertyType::Color},
                {"entity", ScriptPropertyType::Entity},
                {"asset", ScriptPropertyType::Asset}};
  for (const auto &entry : kTypes) {
    if (std::strcmp(name, entry.name) == 0) {
      *out = entry.type;
      return true;
    }
  }
  return false;
}

/// Pushes a vector value as scripts read it: an engine.vec3 for a Vec3, a
/// { r, g, b, a } table for a Color.
void push_vector(lua_State *state, ScriptPropertyType type,
                 const float (&vector)[4]) noexcept {
  if (type == ScriptPropertyType::Vec3) {
    push_vec3_value(state, math::Vec3(vector[0], vector[1], vector[2]));
    return;
  }
  lua_createtable(state, 0, 4);
  static constexpr const char *kChannels[] = {"r", "g", "b", "a"};
  for (std::size_t i = 0U; i < 4U; ++i) {
    lua_pushnumber(state, static_cast<lua_Number>(vector[i]));
    lua_setfield(state, -2, kChannels[i]);
  }
}

/// Reads the declared default at `index` as a vector of `type`: three
/// numbers in a sequence, or an engine.vec3, for a Vec3; three numbers (an
/// alpha of 1) or four for a Color, as the editor's scan reads them.
bool read_vector_default(lua_State *state, int index, ScriptPropertyType type,
                         float (&out)[4]) noexcept {
  math::Vec3 vec{};
  if ((type == ScriptPropertyType::Vec3) && to_vec3_value(state, index, &vec)) {
    out[0] = vec.x;
    out[1] = vec.y;
    out[2] = vec.z;
    return true;
  }
  if (lua_type(state, index) != LUA_TTABLE) {
    return false;
  }
  const lua_Unsigned count = lua_rawlen(state, index);
  if ((count < 3U) || (count > 4U) ||
      ((type == ScriptPropertyType::Vec3) && (count != 3U))) {
    return false;
  }
  out[3] = (type == ScriptPropertyType::Color) ? 1.0F : 0.0F;
  for (lua_Unsigned i = 0U; i < count; ++i) {
    const bool number =
        lua_rawgeti(state, index, static_cast<lua_Integer>(i + 1U)) ==
        LUA_TNUMBER;
    out[i] = static_cast<float>(lua_tonumber(state, -1));
    lua_pop(state, 1);
    if (!number) {
      return false;
    }
  }
  return true;
}

/// Pushes the zero value of `type`.
void push_zero(lua_State *state, ScriptPropertyType type) noexcept {
  switch (type) {
  case ScriptPropertyType::Bool:
    lua_pushboolean(state, 0);
    return;
  case ScriptPropertyType::Integer:
    lua_pushinteger(state, 0);
    return;
  case ScriptPropertyType::Float:
    lua_pushnumber(state, 0.0);
    return;
  case ScriptPropertyType::String:
    lua_pushliteral(state, "");
    return;
  case ScriptPropertyType::Vec3:
  case ScriptPropertyType::Color:
    push_vector(state, type, {0.0F, 0.0F, 0.0F, 0.0F});
    return;
  case ScriptPropertyType::Entity:
  case ScriptPropertyType::Asset:
    // No entity or asset: nil, as Unity's unset object field is null.
    lua_pushnil(state);
    return;
  }
  lua_pushnil(state);
}

/// True when the values table at `values` lists the string `text`.
bool enum_lists(lua_State *state, int values, const char *text) noexcept {
  const lua_Unsigned count = lua_rawlen(state, values);
  bool listed = false;
  for (lua_Unsigned i = 1U; (i <= count) && !listed; ++i) {
    listed = (lua_rawgeti(state, values, static_cast<lua_Integer>(i)) ==
              LUA_TSTRING) &&
             (std::strcmp(lua_tostring(state, -1), text) == 0);
    lua_pop(state, 1);
  }
  return listed;
}

/// Pushes the default of the enum declaration at stack index `entry`: its
/// default when that is one of its values, or its first value when it
/// names none. False, with nothing pushed, for anything else.
bool push_enum_default(lua_State *state, int entry) noexcept {
  if (lua_getfield(state, entry, "values") != LUA_TTABLE) {
    lua_pop(state, 1);
    return false;
  }
  const int values = lua_gettop(state);
  bool found = false;
  if (lua_getfield(state, entry, "default") == LUA_TNIL) {
    lua_pop(state, 1);
    found = lua_rawgeti(state, values, 1) == LUA_TSTRING;
  } else {
    found = (lua_type(state, -1) == LUA_TSTRING) &&
            enum_lists(state, values, lua_tostring(state, -1));
  }
  if (!found) {
    lua_settop(state, values - 1);
    return false;
  }
  lua_remove(state, values);
  return true;
}

/// True when the module at `moduleIndex` declares `name` as an enum that
/// does not list `text`.
bool enum_refuses(lua_State *state, int moduleIndex, const char *name,
                  const char *text) noexcept {
  const int top = lua_gettop(state);
  bool refuses = false;
  if ((lua_getfield(state, moduleIndex, "properties") == LUA_TTABLE) &&
      (lua_getfield(state, -1, name) == LUA_TTABLE) &&
      (lua_getfield(state, -1, "type") == LUA_TSTRING) &&
      (std::strcmp(lua_tostring(state, -1), "enum") == 0) &&
      (lua_getfield(state, -2, "values") == LUA_TTABLE)) {
    refuses = !enum_lists(state, lua_gettop(state), text);
  }
  lua_settop(state, top);
  return refuses;
}

/// Pushes the default of the component declaration at stack index
/// `entry`: nil, as it starts empty. False, with nothing pushed, when it
/// names no component (of = "<key>") or gives a default.
bool push_component_default(lua_State *state, int entry) noexcept {
  const bool named = lua_getfield(state, entry, "of") == LUA_TSTRING;
  const bool defaulted = lua_getfield(state, entry, "default") != LUA_TNIL;
  lua_pop(state, 2);
  if (!named || defaulted) {
    return false;
  }
  lua_pushnil(state);
  return true;
}

/// Pushes the default of the table-form declaration at stack index
/// `entry` and sets `*outType` to its type; false, with nothing pushed,
/// when the type is unknown or the default does not match it.
bool push_table_default(lua_State *state, int entry,
                        ScriptPropertyType *outType) noexcept {
  bool typed = false;
  if (lua_getfield(state, entry, "type") == LUA_TSTRING) {
    if (std::strcmp(lua_tostring(state, -1), "enum") == 0) {
      lua_pop(state, 1);
      *outType = ScriptPropertyType::String;
      return push_enum_default(state, entry);
    }
    if (std::strcmp(lua_tostring(state, -1), "component") == 0) {
      lua_pop(state, 1);
      *outType = ScriptPropertyType::Entity;
      return push_component_default(state, entry);
    }
    typed = type_from_name(lua_tostring(state, -1), outType);
    if (!typed) {
      lua_pop(state, 1);
      return false;
    }
  }
  lua_pop(state, 1);
  if (lua_getfield(state, entry, "default") == LUA_TNIL) {
    lua_pop(state, 1);
    if (typed) {
      push_zero(state, *outType);
    }
    return typed;
  }
  if (typed && (math::script_property_components(*outType) > 0U)) {
    float vector[4] = {};
    const bool read = read_vector_default(state, -1, *outType, vector);
    lua_pop(state, 1);
    if (read) {
      push_vector(state, *outType, vector);
    }
    return read;
  }
  ScriptPropertyType valueType{};
  if (!lua_value_type(state, -1, &valueType)) {
    lua_pop(state, 1);
    return false;
  }
  if (!typed) {
    *outType = valueType;
    return true;
  }
  if ((*outType == ScriptPropertyType::Float) &&
      (valueType == ScriptPropertyType::Integer)) {
    // An integer default of a float property reads as a float.
    const lua_Number value = static_cast<lua_Number>(lua_tointeger(state, -1));
    lua_pop(state, 1);
    lua_pushnumber(state, value);
    return true;
  }
  if (valueType != *outType) {
    lua_pop(state, 1);
    return false;
  }
  return true;
}

/// Pushes the declaration of `name` in the module table at `moduleIndex`
/// as its default value and reads its type. False, with nothing pushed,
/// when the module declares no such property or declares it in a form no
/// property takes.
bool push_declared_default(lua_State *state, int moduleIndex, const char *name,
                           ScriptPropertyType *outType) noexcept {
  if (lua_getfield(state, moduleIndex, "properties") != LUA_TTABLE) {
    lua_pop(state, 1);
    return false;
  }
  const int declarations = lua_gettop(state);
  const int kind = lua_getfield(state, declarations, name);
  if (kind == LUA_TTABLE) {
    // The table form: { type = ..., default = ... }.
    if (!push_table_default(state, lua_gettop(state), outType)) {
      lua_pop(state, 2);
      return false;
    }
    // Leave only the default: drop the entry and the declarations table.
    lua_replace(state, declarations);
    lua_settop(state, declarations);
    return true;
  }
  if (!lua_value_type(state, -1, outType)) {
    lua_pop(state, 2);
    return false;
  }
  lua_replace(state, declarations);
  return true;
}

/// Pushes the id this session addresses the asset `ref` names by, which
/// engine.set_mesh and the other asset bindings take, or nil when no
/// catalogued asset carries it.
void push_asset_id(lua_State *state, const core::AssetRef &ref) noexcept {
  const AssetServices *assets = runtime_binding().assetServices;
  const std::uint64_t id =
      ((assets != nullptr) && (assets->asset_id_for_ref != nullptr))
          ? assets->asset_id_for_ref(ref)
          : 0U;
  if (id == 0U) {
    lua_pushnil(state);
  } else {
    lua_pushinteger(state, static_cast<lua_Integer>(id));
  }
}

/// Pushes an entity property's value: for one the module at `moduleIndex`
/// declares type = "component", of = "<key>", a view of that component of
/// `entity`, nil when it has none; for any other, a handle to `entity`.
void push_entity_value(lua_State *state, runtime::Entity entity,
                       int moduleIndex, const char *name) noexcept {
  const int top = lua_gettop(state);
  const bool component =
      (lua_getfield(state, moduleIndex, "properties") == LUA_TTABLE) &&
      (lua_getfield(state, -1, name) == LUA_TTABLE) &&
      (lua_getfield(state, -1, "of") == LUA_TSTRING);
  if (!component) {
    lua_settop(state, top);
    push_entity_handle(state, entity);
    return;
  }
  push_component_view(state, entity, lua_tostring(state, -1));
  lua_replace(state, top + 1);
  lua_settop(state, top + 1);
}

/// Pushes an override's value as the declared type reads it. An entity
/// reads as a handle to the live entity its persistent id names in
/// `world`, or nil when none is.
void push_override(lua_State *state, const math::ScriptPropertyValue &value,
                   const WorldServices &services, runtime::World *world,
                   int moduleIndex, const char *name) noexcept {
  switch (value.type) {
  case ScriptPropertyType::Bool:
    lua_pushboolean(state, value.boolValue ? 1 : 0);
    return;
  case ScriptPropertyType::Integer:
    lua_pushinteger(state, static_cast<lua_Integer>(value.integerValue));
    return;
  case ScriptPropertyType::Float:
    lua_pushnumber(state, static_cast<lua_Number>(value.floatValue));
    return;
  case ScriptPropertyType::String:
    lua_pushstring(state, value.text);
    return;
  case ScriptPropertyType::Vec3:
  case ScriptPropertyType::Color:
    push_vector(state, value.type, value.vector);
    return;
  case ScriptPropertyType::Entity:
    push_entity_value(
        state,
        (services.find_entity_by_persistent_id != nullptr)
            ? services.find_entity_by_persistent_id(world, value.entity)
            : runtime::kInvalidEntity,
        moduleIndex, name);
    return;
  case ScriptPropertyType::Asset:
    push_asset_id(state, value.asset);
    return;
  }
  lua_pushnil(state);
}

} // namespace

/// `entry` when the script at `moduleIndex` still declares it as its
/// value is: the same type and, for an enum, one of its values. Otherwise
/// reports why the default is used and returns nullptr.
const math::ScriptPropertiesComponent::Override *usable_override(
    lua_State *state, int moduleIndex, const char *scriptPath, const char *name,
    ScriptPropertyType declaredType,
    const math::ScriptPropertiesComponent::Override *entry) noexcept {
  if (entry == nullptr) {
    return nullptr;
  }
  if (entry->value.type != declaredType) {
    // The script changed the property's type since the value was set.
    report_once(scriptPath, name, "mismatch",
                "has a stored value of another type than the script now "
                "declares; the default is used");
    return nullptr;
  }
  if ((declaredType == ScriptPropertyType::String) &&
      enum_refuses(state, moduleIndex, name, entry->value.text)) {
    report_once(scriptPath, name, "option",
                "has a stored value that is not one of its values; the "
                "default is used");
    return nullptr;
  }
  return entry;
}

// engine.get_property(entity, name) -> the entity's value of the property,
// or the declaring script's default when the entity has none; nil, with a
// Warning once per script and property, when no behaviour of the entity
// declares it or the entity has no script. Inside a behaviour's own hook,
// `entity` being that hook's entity, the property is that behaviour's;
// otherwise it is the first of the entity's behaviours that declares it.
int lua_engine_get_property(lua_State *state) noexcept {
  runtime::Entity entity{};
  const char *name = lua_tostring(state, 2);
  if (!read_entity(state, 1, &entity) || (name == nullptr) ||
      !runtime_bound()) {
    lua_pushnil(state);
    return 1;
  }
  const WorldServices &services = *runtime_binding().worldServices;
  runtime::World *world = runtime_binding().world;
  // Copied, since loading a module runs Lua that may edit the list.
  runtime::ScriptComponent script{};
  const runtime::ScriptComponent *live =
      (services.find_script_component_op != nullptr)
          ? services.find_script_component_op(world, entity)
          : nullptr;
  if (live != nullptr) {
    script = *live;
  }
  const std::size_t count = math::script_behaviour_count(script);
  if (count == 0U) {
    report_once("(no script)", name, "noscript",
                "was read for an entity with no script");
    lua_pushnil(state);
    return 1;
  }
  std::size_t first = 0U;
  std::size_t last = count;
  const std::size_t running =
      math::find_script_behaviour(script, running_hook_script(entity));
  if (running < count) {
    first = running;
    last = running + 1U;
  }
  const int top = lua_gettop(state);
  std::size_t behaviour = count;
  ScriptPropertyType declaredType{};
  for (std::size_t b = first; (b < last) && (behaviour == count); ++b) {
    lua_settop(state, top);
    if (push_entity_script_module(state, script.behaviours[b].scriptPath) &&
        push_declared_default(state, lua_gettop(state), name, &declaredType)) {
      behaviour = b;
    }
  }
  if (behaviour == count) {
    report_once(script.behaviours[first].scriptPath, name, "undeclared",
                (last - first == 1U)
                    ? "is not declared in the script's properties table, or "
                      "not as a bool, integer, float, string, vec3, color, "
                      "enum, entity or asset"
                    : "is not declared in any of the entity's scripts, or "
                      "not as a bool, integer, float, string, vec3, color, "
                      "enum, entity or asset");
    lua_settop(state, top);
    lua_pushnil(state);
    return 1;
  }
  const char *scriptPath = script.behaviours[behaviour].scriptPath;
  // Stack: module, default.
  const math::ScriptPropertiesComponent *overrides =
      (services.find_script_properties_op != nullptr)
          ? services.find_script_properties_op(world, entity)
          : nullptr;
  const math::ScriptPropertiesComponent::Override *entry =
      (overrides != nullptr)
          ? math::script_property_override(*overrides, behaviour, name)
          : nullptr;
  entry =
      usable_override(state, top + 1, scriptPath, name, declaredType, entry);
  if (entry != nullptr) {
    push_override(state, entry->value, services, world, top + 1, name);
  } else {
    lua_pushvalue(state, -1);
  }
  lua_replace(state, top + 1);
  lua_settop(state, top + 1);
  return 1;
}

void check_script_property_overrides(runtime::Entity entity,
                                     const char *scriptPath,
                                     std::size_t behaviour) noexcept {
  lua_State *state = current_lua_state();
  if ((state == nullptr) || (scriptPath == nullptr) || !runtime_bound()) {
    return;
  }
  const WorldServices &services = *runtime_binding().worldServices;
  const math::ScriptPropertiesComponent *live =
      (services.find_script_properties_op != nullptr)
          ? services.find_script_properties_op(runtime_binding().world, entity)
          : nullptr;
  if (live == nullptr) {
    return;
  }
  // Copied, since loading the module runs Lua that may edit the values.
  const math::ScriptPropertiesComponent overrides = *live;
  const int top = lua_gettop(state);
  if (!push_entity_script_module(state, scriptPath)) {
    lua_settop(state, top);
    return;
  }
  const std::size_t count =
      std::min<std::size_t>(overrides.count, std::size(overrides.overrides));
  for (std::size_t i = 0U; i < count; ++i) {
    const math::ScriptPropertiesComponent::Override &entry =
        overrides.overrides[i];
    ScriptPropertyType declared{};
    if (entry.behaviour != behaviour) {
      continue;
    }
    if (push_declared_default(state, top + 1, entry.name, &declared)) {
      static_cast<void>(usable_override(state, top + 1, scriptPath,
                                        entry.name, declared, &entry));
    } else {
      report_once(scriptPath, entry.name, "unused",
                  "has a value stored in the scene, but the script does not "
                  "declare it; the value is ignored");
    }
    lua_settop(state, top + 1);
  }
  lua_settop(state, top);
}

void reset_script_property_reports() noexcept { g_reportedCount = 0U; }

} // namespace engine::scripting

// Implements the Lua Language Server definitions declared in
// engine/scripting/lua_definitions.h: one pass over the running VM's
// engine table, the service namespace rows, the math value tables and the
// runtime's component registry, written into one buffer and committed with
// a staged write.

#include "engine/scripting/lua_definitions.h"

#include "binding_util.h"
#include "lua_math_values.h"
#include "lua_state.h"
#include "runtime_binding.h"
#include "script_function.h"
#include "service_namespaces.h"

#include "engine/core/atomic_file.h"
#include "engine/core/file_read.h"
#include "engine/core/logging.h"
#include "engine/core/reflect.h"
#include "engine/scripting/script_property_scan.h"
#include "engine/scripting/services/world_services.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <span>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
}

namespace engine::scripting {

namespace {

/// Bytes the definitions may take: several times the API's size today,
/// so a growing API meets the limit as a logged refusal long after any
/// sensible one.
constexpr std::size_t kCapacity = 512U * 1024U;

/// Names one table's listing can hold, sorted so the file is the same
/// from run to run.
constexpr std::size_t kMaxNames = 1024U;

/// The definitions as they are written: a fixed buffer that refuses what
/// does not fit and remembers that it did.
class DefinitionText final {
public:
  DefinitionText() noexcept : m_data(new(std::nothrow) char[kCapacity]) {}

  bool ok() const noexcept { return (m_data != nullptr) && !m_overflow; }
  const char *data() const noexcept { return m_data.get(); }
  std::size_t size() const noexcept { return m_size; }

  DefinitionText &operator<<(const char *text) noexcept {
    const std::size_t length = std::strlen(text);
    if ((m_data == nullptr) || (length > (kCapacity - m_size))) {
      m_overflow = true;
      return *this;
    }
    std::memcpy(&m_data[m_size], text, length);
    m_size += length;
    return *this;
  }

private:
  std::unique_ptr<char[]> m_data;
  std::size_t m_size = 0U;
  bool m_overflow = false;
};

/// The keys of the table at `index` that are strings, sorted; their
/// storage is the table's, valid while it is on the stack unchanged.
std::size_t sorted_keys(lua_State *state, int index,
                        std::array<const char *, kMaxNames> &names) noexcept {
  index = lua_absindex(state, index);
  std::size_t count = 0U;
  lua_pushnil(state);
  while (lua_next(state, index) != 0) {
    if ((lua_type(state, -2) == LUA_TSTRING) && (count < names.size())) {
      names[count++] = lua_tostring(state, -2);
    }
    lua_pop(state, 1);
  }
  std::sort(names.begin(), names.begin() + count,
            [](const char *a, const char *b) { return std::strcmp(a, b) < 0; });
  return count;
}

/// The LuaLS type of the value at the top of the stack, for a field that
/// is not a function: an engine constant or a math value's constant.
const char *value_type(lua_State *state) noexcept {
  switch (lua_type(state, -1)) {
  case LUA_TNUMBER:
    return (lua_isinteger(state, -1) != 0) ? "integer" : "number";
  case LUA_TSTRING:
    return "string";
  case LUA_TBOOLEAN:
    return "boolean";
  case LUA_TTABLE:
    return "table";
  default:
    break;
  }
  if (luaL_getmetafield(state, -1, "__name") == LUA_TSTRING) {
    const char *name = lua_tostring(state, -1);
    lua_pop(state, 1);
    return name; // the math value's global name, its class
  }
  return "any";
}

/// One "---@field name type" line for engine function `name`: its
/// registered signature, or fun(...): any.
void write_function_field(lua_State *state, DefinitionText &out,
                          const char *name) noexcept {
  push_script_function_signature(state, name);
  const char *signature = lua_tostring(state, -1);
  out << "---@field " << name << " "
      << ((signature != nullptr) ? signature : "fun(...): any") << "\n";
  lua_pop(state, 1);
}

/// The engine table's fields: each function with its signature and each
/// constant with its type. get_component and get_property are declared
/// after the class, with an overload per component and per property.
void write_engine_class(lua_State *state, DefinitionText &out) noexcept {
  out << "---The engine API every script reaches.\n---@class engine\n";
  lua_getglobal(state, "engine");
  std::array<const char *, kMaxNames> names{};
  const std::size_t count = sorted_keys(state, -1, names);
  for (std::size_t i = 0U; i < count; ++i) {
    if ((std::strcmp(names[i], "get_component") == 0) ||
        (std::strcmp(names[i], "get_property") == 0)) {
      continue;
    }
    lua_getfield(state, -1, names[i]);
    if (lua_isfunction(state, -1)) {
      lua_pop(state, 1);
      write_function_field(state, out, names[i]);
      continue;
    }
    out << "---@field " << names[i] << " " << value_type(state) << "\n";
    lua_pop(state, 1);
  }
  lua_pop(state, 1);
  out << "engine = {}\n\n";
}

/// The LuaLS type a reflected field reads as in a component view.
const char *field_type(core::TypeField::Kind kind) noexcept {
  switch (kind) {
  case core::TypeField::Kind::Float:
    return "number";
  case core::TypeField::Kind::Int32:
  case core::TypeField::Kind::Uint32:
    return "integer";
  case core::TypeField::Kind::Bool:
    return "boolean";
  case core::TypeField::Kind::Vec2:
    return "vec2";
  case core::TypeField::Kind::Vec3:
    return "vec3";
  case core::TypeField::Kind::Vec4:
    return "number[]";
  case core::TypeField::Kind::Quat:
    return "quat";
  }
  return "any";
}

/// The world's component registry, or null without a bound runtime.
const WorldServices *component_registry(std::size_t *count) noexcept {
  const WorldServices *services =
      runtime_bound() ? runtime_binding().worldServices : nullptr;
  if ((services == nullptr) || (services->component_type_count == nullptr) ||
      (services->component_type_at == nullptr)) {
    *count = 0U;
    return nullptr;
  }
  *count = services->component_type_count();
  return services;
}

/// Registry type `index`'s scene key and descriptor; false for a row that
/// has none.
bool component_type(const WorldServices &services, std::size_t index,
                    const char **key,
                    const core::TypeDescriptor **descriptor) noexcept {
  return services.component_type_at(index, key, descriptor) &&
         (*key != nullptr) && (*descriptor != nullptr);
}

/// The Components table naming each component the runtime registers, and
/// a class per component of its reflected fields, as a view reads them.
void write_components(DefinitionText &out) noexcept {
  std::size_t count = 0U;
  const WorldServices *services = component_registry(&count);
  out << "---Every component type a view can show, by its name.\n"
         "---@class ComponentTypes\n";
  for (std::size_t i = 0U; i < count; ++i) {
    const char *key = nullptr;
    const core::TypeDescriptor *descriptor = nullptr;
    if (component_type(*services, i, &key, &descriptor)) {
      out << "---@field " << key << " \"" << key << "\"\n";
    }
  }
  out << "---@type ComponentTypes\nComponents = {}\n\n";
  for (std::size_t i = 0U; i < count; ++i) {
    const char *key = nullptr;
    const core::TypeDescriptor *descriptor = nullptr;
    if (!component_type(*services, i, &key, &descriptor)) {
      continue;
    }
    out << "---A view of an entity's " << key << ".\n---@class " << key << "\n";
    for (std::size_t f = 0U; f < descriptor->fieldCount; ++f) {
      const core::TypeField &field = descriptor->fields[f];
      out << "---@field " << field.name << " " << field_type(field.kind)
          << "\n";
    }
    out << "\n";
  }
}

/// engine.get_component, with an overload returning each component's view.
void write_get_component(DefinitionText &out) noexcept {
  out << "---A view of `entity`'s component of `type`, or nil when it has "
         "none.\n";
  std::size_t count = 0U;
  const WorldServices *services = component_registry(&count);
  for (std::size_t i = 0U; i < count; ++i) {
    const char *key = nullptr;
    const core::TypeDescriptor *descriptor = nullptr;
    if (component_type(*services, i, &key, &descriptor)) {
      out << "---@overload fun(entity: Entity, type: \"" << key
          << "\"): " << key << "?\n";
    }
  }
  out << "---@param entity Entity\n---@param type string\n---@return table?\n"
         "function engine.get_component(entity, type) end\n\n";
}

/// Most bytes of a script whose properties the definitions read: the bound
/// the editor's scan holds, past what a person edits by hand.
constexpr std::size_t kMaxScriptBytes = 4U * 1024U * 1024U;

/// True when `text` can stand inside a LuaLS string literal type as it is:
/// no quote, backslash or control character.
bool literal_safe(const char *text) noexcept {
  for (const char *c = text; *c != '\0'; ++c) {
    if ((*c == '"') || (*c == '\\') ||
        (static_cast<unsigned char>(*c) < 0x20U)) {
      return false;
    }
  }
  return true;
}

/// A string property's type: its values as literals for an enum whose
/// values can be written so, string otherwise.
void write_string_type(DefinitionText &out,
                       const ScriptPropertyDecl &decl) noexcept {
  bool literals = decl.optionCount > 0U;
  for (std::size_t i = 0U; literals && (i < decl.optionCount); ++i) {
    literals = literal_safe(script_property_option(decl, i));
  }
  if (!literals) {
    out << "string";
    return;
  }
  for (std::size_t i = 0U; i < decl.optionCount; ++i) {
    out << ((i == 0U) ? "\"" : "|\"") << script_property_option(decl, i)
        << "\"";
  }
}

/// The type `decl` reads as through engine.get_property
/// (script_property_bindings.cpp): an entity or asset property is nil when
/// it names nothing, and an entity limited to a component reads as that
/// component's view.
void write_property_type(DefinitionText &out,
                         const ScriptPropertyDecl &decl) noexcept {
  switch (decl.defaultValue.type) {
  case math::ScriptPropertyType::Bool:
    out << "boolean";
    return;
  case math::ScriptPropertyType::Integer:
    out << "integer";
    return;
  case math::ScriptPropertyType::Float:
    out << "number";
    return;
  case math::ScriptPropertyType::String:
    write_string_type(out, decl);
    return;
  case math::ScriptPropertyType::Vec3:
    out << "vec3";
    return;
  case math::ScriptPropertyType::Color:
    out << "{r: number, g: number, b: number, a: number}";
    return;
  case math::ScriptPropertyType::Entity:
    out << ((decl.component[0] != '\0') ? decl.component : "Entity") << "?";
    return;
  case math::ScriptPropertyType::Asset:
    out << "integer?";
    return;
  }
  out << "any";
}

/// Reads the script at `path` into `buffer` and scans its property
/// declarations into `schema`. False, logged, when it cannot be read.
bool scan_script_file(const char *path, char *buffer,
                      ScriptPropertySchema *schema) noexcept {
  char osPath[1024] = {};
  std::size_t size = 0U;
  if (!resolve_script_os_path(path, osPath, sizeof(osPath)) ||
      (core::read_whole_file(osPath, buffer, kMaxScriptBytes, &size) !=
       core::FileReadResult::Ok)) {
    char message[320] = {};
    std::snprintf(message, sizeof(message),
                  "lua definitions: the script '%s' could not be read", path);
    core::log_message(core::LogLevel::Error, "scripting", message);
    return false;
  }
  scan_script_properties(buffer, size, schema);
  return true;
}

/// An overload of engine.get_property per property `schema` declares
/// whose name can be written as a literal.
void write_property_overloads(DefinitionText &out,
                              const ScriptPropertySchema &schema) noexcept {
  for (std::size_t i = 0U; i < schema.count; ++i) {
    const ScriptPropertyDecl &decl = schema.properties[i];
    if (literal_safe(decl.name)) {
      out << "---@overload fun(entity: Entity, name: \"" << decl.name
          << "\"): ";
      write_property_type(out, decl);
      out << "\n";
    }
  }
}

/// engine.get_property, with an overload per property the scripts at
/// `scripts` declare, in their order. False, logged, when one of them
/// cannot be read or the buffers cannot be had.
bool write_get_property(DefinitionText &out,
                        std::span<const char *const> scripts) noexcept {
  out << "---`entity`'s value of its script property `name`, or nil when no "
         "script of it declares one.\n";
  if (!scripts.empty()) {
    // WORKAROUND: clang-cl 22 in C++23 constant-evaluates a const local's
    // nothrow new and, for an array past its 2^20-element evaluation limit,
    // folds the null check below to true though the allocation succeeds.
    // The buffer stays non-const until clang treats that limit as "not a
    // constant" rather than as a null result.
    std::unique_ptr<char[]> buffer(new (std::nothrow) char[kMaxScriptBytes]);
    const std::unique_ptr<ScriptPropertySchema> schema(
        new (std::nothrow) ScriptPropertySchema());
    if ((buffer == nullptr) || (schema == nullptr)) {
      core::log_message(core::LogLevel::Error, "scripting",
                        "lua definitions: no memory to read the scripts");
      return false;
    }
    for (const char *path : scripts) {
      if (!scan_script_file(path, buffer.get(), schema.get())) {
        return false;
      }
      write_property_overloads(out, *schema);
    }
  }
  out << "---@param entity Entity\n---@param name string\n---@return any\n"
         "function engine.get_property(entity, name) end\n\n";
  return true;
}

/// The members of service namespace rows [first, last), each the engine
/// function its row names, so it carries that function's signature.
void write_namespace(lua_State *state, DefinitionText &out,
                     const ServiceMember *rows, std::size_t first,
                     std::size_t last) noexcept {
  out << "---@class " << rows[first].space << "Namespace\n";
  for (std::size_t i = first; i < last; ++i) {
    push_script_function_signature(state, rows[i].engineName);
    const char *signature = lua_tostring(state, -1);
    out << "---@field " << rows[i].name << " "
        << ((signature != nullptr) ? signature : "fun(...): any") << "\n";
    lua_pop(state, 1);
  }
  out << "---@type " << rows[first].space << "Namespace\n"
      << rows[first].space << " = {}\n\n";
}

/// Every service namespace: Physics, Audio, Scene and the rest.
void write_namespaces(lua_State *state, DefinitionText &out) noexcept {
  std::size_t count = 0U;
  const ServiceMember *rows = service_members(&count);
  for (std::size_t first = 0U; first < count;) {
    std::size_t last = first;
    while ((last < count) &&
           (std::strcmp(rows[last].space, rows[first].space) == 0)) {
      ++last;
    }
    write_namespace(state, out, rows, first, last);
    first = last;
  }
}

/// One operator a math value's metatable may define: the metamethod, and
/// the LuaLS operator annotation it is declared by when the metatable
/// holds it.
struct MathOperator final {
  const char *metamethod;
  const char *annotation;
};

/// A math value lua_math_values.h installs: its global and class name, its
/// type's metatable, its components, its constructor's parameters, and the
/// operators its metamethods take (each declared only when the metatable
/// defines it).
struct MathValue final {
  const char *name;
  const char *metatable;
  const char *components;
  const char *parameters;
  std::array<MathOperator, 5> operators;
};

constexpr MathValue kMathValues[] = {
    {"vec2",
     "engine.vec2",
     "x y",
     "x: number, y: number",
     {{{"__add", "add(vec2): vec2"},
       {"__sub", "sub(vec2): vec2"},
       {"__mul", "mul(number): vec2"},
       {"__div", "div(number): vec2"},
       {"__unm", "unm: vec2"}}}},
    {"vec3",
     "engine.vec3",
     "x y z",
     "x: number, y: number, z: number",
     {{{"__add", "add(vec3): vec3"},
       {"__sub", "sub(vec3): vec3"},
       {"__mul", "mul(number): vec3"},
       {"__div", "div(number): vec3"},
       {"__unm", "unm: vec3"}}}},
    {"quat",
     "engine.quat",
     "x y z w",
     "x: number, y: number, z: number, w: number",
     {{{"__mul", "mul(vec3): vec3"},
       {"__mul", "mul(quat): quat"},
       {nullptr, nullptr},
       {nullptr, nullptr},
       {nullptr, nullptr}}}},
};

/// The operators `value`'s metatable defines.
void write_math_operators(lua_State *state, DefinitionText &out,
                          const MathValue &value) noexcept {
  luaL_getmetatable(state, value.metatable);
  for (const MathOperator &op : value.operators) {
    if ((op.metamethod == nullptr) || !lua_istable(state, -1)) {
      continue;
    }
    lua_getfield(state, -1, op.metamethod);
    if (lua_isfunction(state, -1)) {
      out << "---@operator " << op.annotation << "\n";
    }
    lua_pop(state, 1);
  }
  lua_pop(state, 1);
}

void write_math_value(lua_State *state, DefinitionText &out,
                      const MathValue &value) noexcept {
  out << "---@class " << value.name << "\n";
  for (const char *c = value.components; *c != '\0'; ++c) {
    if (*c != ' ') {
      const char component[2] = {*c, '\0'};
      out << "---@field " << component << " number\n";
    }
  }
  write_math_operators(state, out, value);
  lua_getglobal(state, value.name);
  std::array<const char *, kMaxNames> names{};
  const std::size_t count =
      lua_istable(state, -1) ? sorted_keys(state, -1, names) : 0U;
  for (std::size_t i = 0U; i < count; ++i) {
    lua_getfield(state, -1, names[i]);
    const char *signature = math_function_signature(value.name, names[i]);
    out << "---@field " << names[i] << " "
        << (!lua_isfunction(state, -1) ? value_type(state)
            : (signature != nullptr)   ? signature
                                       : "fun(...): any")
        << "\n";
    lua_pop(state, 1);
  }
  lua_pop(state, 1);
  out << "---@overload fun(): " << value.name << "\n"
      << "---@overload fun(" << value.parameters << "): " << value.name << "\n"
      << value.name << " = {}\n\n";
}

} // namespace

bool write_lua_definitions(const char *path,
                           std::span<const char *const> scripts) noexcept {
  lua_State *state = current_lua_state();
  if ((state == nullptr) || (path == nullptr)) {
    core::log_message(core::LogLevel::Error, "scripting",
                      "lua definitions: scripting is not running");
    return false;
  }
  DefinitionText out{};
  out << "---@meta engine\n"
         "-- The engine's scripting API for the Lua Language Server, "
         "written by the engine\n"
         "-- from the API its scripts run against. Do not edit: it is "
         "rewritten whole.\n\n"
         "---An entity's handle.\n---@alias Entity integer\n\n";
  for (const MathValue &value : kMathValues) {
    write_math_value(state, out, value);
  }
  write_engine_class(state, out);
  write_components(out);
  write_get_component(out);
  if (!write_get_property(out, scripts)) {
    return false;
  }
  write_namespaces(state, out);
  if (!out.ok()) {
    core::log_message(core::LogLevel::Error, "scripting",
                      "lua definitions: they outgrew their buffer");
    return false;
  }
  if (!core::atomic_write_file(path, out.data(), out.size())) {
    core::log_message(core::LogLevel::Error, "scripting",
                      "lua definitions: the file could not be written");
    return false;
  }
  return true;
}

} // namespace engine::scripting

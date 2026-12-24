// Verifies Lua's component views through the production bridge (#1318):
// every component type the registry and the reflection schema describe is
// added to an entity with a distinct value in each reflected field (or
// its defaults, where the World validates a patterned value away), and
// a generated script reads each field back through
// engine.get_component(entity, Components.<Type>) and compares it exactly
// with the C++ value: floats as hex literals, vectors and quaternions
// component by component. A second generated script writes a new value
// into every field the World keeps whole, through views, while the queue
// is held, and the flush leaves exactly those values in the World. Also:
// an entity without the type reads nil; an unknown type, an unreflected
// field, a value of the wrong kind or range, a value the World refuses
// and a type too large to queue are errors that leave the view unchanged;
// Components names every viewable type and nothing else; a view reads a
// write still queued; and the same edits made through engine.* setters
// and through views, applied now and queued, leave the same state hash.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "../test_harness.h"
#include "component_registry.h"
#include "deferred_mutations.h"
#include "engine/core/logging.h"
#include "engine/core/reflect.h"
#include "engine/core/service_locator.h"
#include "engine/runtime/reflect_types.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/deferred_mutations.h"
#include "engine/scripting/scripting.h"
#include "entity_handle.h"
#include "scripting_test_hooks.h"

namespace {

namespace rt = engine::runtime;
namespace sc = engine::scripting;
using engine::core::TypeDescriptor;
using engine::core::TypeField;

constexpr const char *kScriptPath = "lua_component_views_test.lua";

/// A float literal Lua reads back to exactly `value`.
std::string literal(float value) {
  char text[64] = {};
  std::snprintf(text, sizeof(text), "%a", static_cast<double>(value));
  return text;
}

/// The entity's Lua handle, as a literal.
std::string handle_value(rt::Entity entity) {
  lua_Integer handle = 0;
  static_cast<void>(sc::encode_lua_entity_handle(entity, &handle));
  return std::to_string(handle);
}

/// Writes a distinct value into each reflected field of `bytes`, seeded by
/// the field's position so no two fields share one.
void pattern(const TypeDescriptor &descriptor, unsigned char *bytes,
             std::uint32_t seed) {
  for (std::size_t i = 0U; i < descriptor.fieldCount; ++i) {
    const TypeField &field = descriptor.fields[i];
    const float base = 0.25F + (static_cast<float>(seed + i) * 0.125F);
    unsigned char *at = bytes + field.offset;
    switch (field.kind) {
    case TypeField::Kind::Float:
      std::memcpy(at, &base, sizeof(float));
      break;
    case TypeField::Kind::Int32:
    case TypeField::Kind::Uint32: {
      const std::uint32_t value = (seed + static_cast<std::uint32_t>(i)) % 2U;
      std::memcpy(at, &value, sizeof(value));
      break;
    }
    case TypeField::Kind::Bool: {
      const bool value = ((seed + i) % 2U) == 0U;
      std::memcpy(at, &value, sizeof(value));
      break;
    }
    case TypeField::Kind::Vec2:
    case TypeField::Kind::Vec3:
    case TypeField::Kind::Vec4: {
      const std::size_t n = field.size / sizeof(float);
      for (std::size_t c = 0U; c < n; ++c) {
        const float v = base + (static_cast<float>(c) * 0.5F);
        std::memcpy(at + (c * sizeof(float)), &v, sizeof(float));
      }
      break;
    }
    case TypeField::Kind::Quat:
      break; // the identity a default holds is a valid rotation
    }
  }
}

/// Lua comparing `expr` with the field's C++ value at `at`.
std::string compare(const TypeField &field, const unsigned char *at,
                    const std::string &expr, const std::string &what) {
  float f[4] = {};
  std::string out;
  const auto check = [&](const std::string &lhs, const std::string &rhs) {
    out += "  if " + lhs + " ~= " + rhs + " then error('" + what + ": ' .. tostring(" + lhs + ")) end\n";
  };
  switch (field.kind) {
  case TypeField::Kind::Float:
    std::memcpy(f, at, sizeof(float));
    check(expr, literal(f[0]));
    break;
  case TypeField::Kind::Int32: {
    std::int32_t v = 0;
    std::memcpy(&v, at, sizeof(v));
    check(expr, std::to_string(v));
    break;
  }
  case TypeField::Kind::Uint32: {
    std::uint32_t v = 0U;
    std::memcpy(&v, at, sizeof(v));
    check(expr, std::to_string(v));
    break;
  }
  case TypeField::Kind::Bool: {
    bool v = false;
    std::memcpy(&v, at, sizeof(v));
    check(expr, v ? "true" : "false");
    break;
  }
  case TypeField::Kind::Vec2:
  case TypeField::Kind::Vec3:
  case TypeField::Kind::Vec4:
  case TypeField::Kind::Quat: {
    const char *axes[] = {"x", "y", "z", "w"};
    const std::size_t n = field.size / sizeof(float);
    std::memcpy(f, at, n * sizeof(float));
    for (std::size_t c = 0U; c < n; ++c) {
      check(expr + "." + axes[c], literal(f[c]));
    }
    break;
  }
  }
  return out;
}

/// The Lua value literal of the field held at `at`.
std::string lua_value(const TypeField &field, const unsigned char *at) {
  float f[4] = {};
  std::memcpy(f, at, (field.size < sizeof(f)) ? field.size : sizeof(f));
  switch (field.kind) {
  case TypeField::Kind::Float:
    return literal(f[0]);
  case TypeField::Kind::Int32: {
    std::int32_t v = 0;
    std::memcpy(&v, at, sizeof(v));
    return std::to_string(v);
  }
  case TypeField::Kind::Uint32: {
    std::uint32_t v = 0U;
    std::memcpy(&v, at, sizeof(v));
    return std::to_string(v);
  }
  case TypeField::Kind::Bool: {
    bool v = false;
    std::memcpy(&v, at, sizeof(v));
    return v ? "true" : "false";
  }
  case TypeField::Kind::Vec2:
    return "vec2(" + literal(f[0]) + ", " + literal(f[1]) + ")";
  case TypeField::Kind::Vec3:
    return "vec3(" + literal(f[0]) + ", " + literal(f[1]) + ", " +
           literal(f[2]) + ")";
  case TypeField::Kind::Quat:
    return "quat(" + literal(f[0]) + ", " + literal(f[1]) + ", " +
           literal(f[2]) + ", " + literal(f[3]) + ")";
  case TypeField::Kind::Vec4:
    return "{x = " + literal(f[0]) + ", y = " + literal(f[1]) +
           ", z = " + literal(f[2]) + ", w = " + literal(f[3]) + "}";
  }
  return "nil";
}

/// Sets the field at `at` to a value unlike the one it holds.
void change_field(const TypeField &field, unsigned char *at, float base) {
  switch (field.kind) {
  case TypeField::Kind::Float:
    std::memcpy(at, &base, sizeof(float));
    return;
  case TypeField::Kind::Int32:
  case TypeField::Kind::Uint32: {
    std::uint32_t v = 0U;
    std::memcpy(&v, at, sizeof(v));
    v = (v == 0U) ? 1U : 0U;
    std::memcpy(at, &v, sizeof(v));
    return;
  }
  case TypeField::Kind::Bool: {
    bool v = false;
    std::memcpy(&v, at, sizeof(v));
    v = !v;
    std::memcpy(at, &v, sizeof(v));
    return;
  }
  case TypeField::Kind::Quat: {
    const float half[4] = {0.0F, 1.0F, 0.0F, 0.0F}; // a half turn about y
    std::memcpy(at, half, sizeof(half));
    return;
  }
  case TypeField::Kind::Vec2:
  case TypeField::Kind::Vec3:
  case TypeField::Kind::Vec4:
    for (std::size_t c = 0U; c < field.size / sizeof(float); ++c) {
      const float v = base + (static_cast<float>(c) * 0.25F);
      std::memcpy(at + (c * sizeof(float)), &v, sizeof(float));
    }
    return;
  }
}

/// What the generated writes of one type must leave in the World.
struct WriteCheck final {
  std::string key;
  rt::Entity target{};
  const TypeDescriptor *descriptor = nullptr;
  /// The component the World settles the last write to.
  std::vector<unsigned char> expected;
  std::vector<std::size_t> fields;
  bool (*read)(const rt::World &world, rt::Entity entity,
               void *out) = nullptr;
  /// Fields the World settled to exactly the value written.
  int keptAsWritten = 0;
};

template <typename T, bool (rt::World::*Get)(rt::Entity, T *) const noexcept>
bool read_as(const rt::World &world, rt::Entity entity, void *out) {
  return (world.*Get)(entity, static_cast<T *>(out));
}

/// Plans writes of type T on `target`, a copy of the read entity that
/// only this type's writes touch, so no other type's write recomputes its
/// derived fields. Each reflected field the World keeps whole when set
/// alone gets a new value in one generated view write. The last write
/// carries them all, so the flush must leave what the World makes of that
/// whole component, settled here on the target and put back after.
/// A type too large to queue gets a generated refusal check instead.
template <typename T, bool (rt::World::*Add)(rt::Entity, const T &) noexcept,
          bool (rt::World::*Get)(rt::Entity, T *) const noexcept>
void plan_writes(rt::World &world, rt::Entity target, const char *key,
                 const char *reflectedName, std::string *script,
                 std::vector<WriteCheck> *checks) {
  const TypeDescriptor *descriptor =
      engine::core::global_type_registry().find_type(reflectedName);
  T stored{};
  if ((descriptor == nullptr) || (descriptor->fieldCount == 0U) ||
      !(world.*Get)(target, &stored)) {
    return;
  }
  const auto *storedBytes = reinterpret_cast<const unsigned char *>(&stored);
  const std::string view = "engine.get_component(" + handle_value(target) +
                           ", Components." + key + ")";
  if (sizeof(T) > sc::kMaxQueuedComponentBytes) {
    const TypeField &field = descriptor->fields[0];
    *script += "  if pcall(function() " + view + "." + field.name + " = " +
               lua_value(field, storedBytes + field.offset) +
               " end) then error('" + key + " took a write too large to "
               "queue') end\n";
    return;
  }
  WriteCheck check{key, target, descriptor, {}, {}, &read_as<T, Get>};
  T planned = stored;
  auto *plannedBytes = reinterpret_cast<unsigned char *>(&planned);
  std::string body;
  for (std::size_t i = 0U; i < descriptor->fieldCount; ++i) {
    const TypeField &field = descriptor->fields[i];
    T alone = stored;
    auto *aloneBytes = reinterpret_cast<unsigned char *>(&alone);
    change_field(field, aloneBytes + field.offset,
                 3.5F + (static_cast<float>(i) * 0.75F));
    T kept{};
    const bool whole =
        (world.*Add)(target, alone) && (world.*Get)(target, &kept) &&
        (std::memcmp(reinterpret_cast<const unsigned char *>(&kept) +
                         field.offset,
                     aloneBytes + field.offset, field.size) == 0);
    static_cast<void>((world.*Add)(target, stored));
    if (!whole) {
      continue;
    }
    std::memcpy(plannedBytes + field.offset, aloneBytes + field.offset,
                field.size);
    body += "    v." + std::string(field.name) + " = " +
            lua_value(field, aloneBytes + field.offset) + "\n";
    check.fields.push_back(i);
  }
  T settled{};
  const bool settles = (world.*Add)(target, planned) &&
                       (world.*Get)(target, &settled);
  static_cast<void>((world.*Add)(target, stored));
  if (check.fields.empty() || !settles) {
    return;
  }
  const auto *settledBytes = reinterpret_cast<const unsigned char *>(&settled);
  check.expected.assign(settledBytes, settledBytes + sizeof(T));
  for (const std::size_t i : check.fields) {
    const TypeField &field = descriptor->fields[i];
    check.keptAsWritten +=
        (std::memcmp(settledBytes + field.offset, plannedBytes + field.offset,
                     field.size) == 0)
            ? 1
            : 0;
  }
  *script += "  do\n    local v = " + view + "\n" + body + "  end\n";
  checks->push_back(std::move(check));
}

template <typename T, bool (rt::World::*Add)(rt::Entity, const T &) noexcept,
          bool (rt::World::*Get)(rt::Entity, T *) const noexcept>
void copy_row(rt::World &world, rt::Entity from, rt::Entity to) {
  T value{};
  if ((world.*Get)(from, &value)) {
    static_cast<void>((world.*Add)(to, value));
  }
}

/// A new entity holding a copy of each of `from`'s components.
rt::Entity copy_of(rt::World &world, rt::Entity from) {
  const rt::Entity to = world.create_entity();
#define ENGINE_COPY_ROW(Type, key, getter, adder, remover)                     \
  copy_row<rt::Type, &rt::World::adder, &rt::World::getter>(world, from, to);
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_COPY_ROW)
#undef ENGINE_COPY_ROW
  return to;
}

/// Adds every viewable type to `entity` and returns the script that
/// checks each reflected field; `typesChecked` and `fieldsChecked` count
/// them.
template <typename T, bool (rt::World::*Add)(rt::Entity, const T &) noexcept,
          bool (rt::World::*Get)(rt::Entity, T *) const noexcept>
void add_and_check(rt::World &world, rt::Entity entity, const char *key,
                   const char *reflectedName, std::uint32_t seed,
                   std::string *script, int *typesChecked,
                   int *fieldsChecked) {
  const TypeDescriptor *descriptor =
      engine::core::global_type_registry().find_type(reflectedName);
  if (descriptor == nullptr) {
    return;
  }
  T value{};
  pattern(*descriptor, reinterpret_cast<unsigned char *>(&value), seed);
  if (!(world.*Add)(entity, value)) {
    value = T{};
    if (!(world.*Add)(entity, value)) {
      *script += "error('" + std::string(key) + " could not be added')\n";
      return;
    }
  }
  T stored{};
  static_cast<void>((world.*Get)(entity, &stored));
  const auto *bytes = reinterpret_cast<const unsigned char *>(&stored);
  *script += "do\n  local v = engine.get_component(E, Components." +
             std::string(key) + ")\n  if v == nil then error('" + key +
             " reads nil') end\n";
  for (std::size_t i = 0U; i < descriptor->fieldCount; ++i) {
    const TypeField &field = descriptor->fields[i];
    *script += compare(field, bytes + field.offset,
                       "v." + std::string(field.name),
                       std::string(key) + "." + field.name);
    ++*fieldsChecked;
  }
  *script += "end\n";
  ++*typesChecked;
}

bool write_script(const std::string &text) {
  FILE *f = nullptr;
#ifdef _WIN32
  if ((fopen_s(&f, kScriptPath, "wb") != 0) || (f == nullptr)) {
    return false;
  }
#else
  f = std::fopen(kScriptPath, "wb");
  if (f == nullptr) {
    return false;
  }
#endif
  const bool ok = std::fwrite(text.data(), 1U, text.size(), f) == text.size();
  return (std::fclose(f) == 0) && ok;
}

/// The refusals, with the light type's scene key in `lightKey`.
std::string refusal_checks(const char *lightKey) {
  const std::string light(lightKey);
  return "function rejects()\n"
         "  if engine.get_component(B, Components." + light + ") ~= nil then\n"
         "    error('a bare scene object reads a light')\n"
         "  end\n"
         "  if engine.get_component(B, Components.Transform) == nil then\n"
         "    error('a scene object reads no Transform')\n"
         "  end\n"
         "  if pcall(engine.get_component, E, 'NoSuchType') then\n"
         "    error('an unknown type was not an error')\n"
         "  end\n"
         "  local v = engine.get_component(E, Components.Transform)\n"
         "  if pcall(function() v.nothing = 1 end) then\n"
         "    error('an unreflected field took a write')\n"
         "  end\n"
         "  local scale = v.scale\n"
         "  if pcall(function() v.scale = 5 end) then\n"
         "    error('a number became a vec3')\n"
         "  end\n"
         "  if v.scale.x ~= scale.x then error('a refused kind changed the view') end\n"
         "  local c = engine.get_component(E, Components.CameraComponent)\n"
         "  local projection = c.projection\n"
         "  if pcall(function() c.projection = -1 end) then\n"
         "    error('a negative value became a Uint32')\n"
         "  end\n"
         "  if pcall(function() c.projection = 7 end) then\n"
         "    error('the World took an unknown projection')\n"
         "  end\n"
         "  if c.projection ~= projection then error('a refused value changed the view') end\n"
         "  if engine.get_component(E, Components.CameraComponent).projection ~= projection then\n"
         "    error('a refused value reached the World')\n"
         "  end\n"
         "  if Components.NoSuchType ~= nil then\n"
         "    error('Components names a type that does not exist')\n"
         "  end\n"
         "end\n"
         "function queued()\n"
         "  engine.set_position(B, vec3(7, 8, 9))\n"
         "  local p = engine.get_component(B, Components.Transform).position\n"
         "  if p.x ~= 7 or p.y ~= 8 or p.z ~= 9 then\n"
         "    error('a view missed a queued write: ' .. tostring(p))\n"
         "  end\n"
         "end\n";
}

/// A write applied now, and the same edits through engine.* setters and
/// through views, for the parity check; `body` and `light` and `camera`
/// are those types' scene keys.
std::string write_paths(const char *body, const char *light,
                        const char *camera) {
  const std::string b(body);
  const std::string l(light);
  const std::string c(camera);
  return "function immediate()\n"
         "  engine.get_component(B, Components.Transform).scale = vec3(3, 3, 3)\n"
         "  if engine.get_component(B, Components.Transform).scale.y ~= 3 then\n"
         "    error('a write applied now does not read back')\n"
         "  end\n"
         "end\n"
         "function via_engine(e)\n"
         "  engine.set_position(e, vec3(1, 2, 3))\n"
         "  engine.set_scale(e, vec3(2, 2, 2))\n"
         "  engine.set_light_intensity(e, 4.5)\n"
         "  engine.set_camera_component_priority(e, 3)\n"
         "  engine.set_velocity(e, vec3(0, 1, 0))\n"
         "end\n"
         "function via_views(e)\n"
         "  local t = engine.get_component(e, Components.Transform)\n"
         "  t.position = vec3(1, 2, 3)\n"
         "  t.scale = vec3(2, 2, 2)\n"
         "  engine.get_component(e, Components." + l + ").intensity = 4.5\n"
         "  engine.get_component(e, Components." + c + ").priority = 3\n"
         "  engine.get_component(e, Components." + b + ").velocity = vec3(0, 1, 0)\n"
         "end\n"
         "function engine_now() via_engine(P) end\n"
         "function engine_queued() via_engine(Q) end\n"
         "function views_now() via_views(P) end\n"
         "function views_queued() via_views(Q) end\n";
}

/// Two entities, P and Q, each with a Transform, a dynamic body, a light
/// and a camera at their defaults.
void make_parity_entities(rt::World &world, rt::Entity *p, rt::Entity *q) {
  for (rt::Entity *entity : {p, q}) {
    *entity = world.create_scene_object();
    rt::RigidBody body{};
    body.inverseMass = 1.0F;
    static_cast<void>(world.add_rigid_body(*entity, body));
    static_cast<void>(world.add_light_component(*entity, rt::LightComponent{}));
    static_cast<void>(
        world.add_camera_component(*entity, rt::CameraComponent{}));
  }
}

/// Binds `world`, runs `now` with writes applying at once and `queued`
/// with the queue held, flushes, and returns the World's state hash, or 0
/// when a function failed.
std::uint64_t run_parity(engine::core::ServiceLocator &locator,
                         rt::World &world, const char *now,
                         const char *queued) {
  rt::bind_scripting_runtime(&world, locator);
  bool ok = sc::call_script_function(now);
  sc::hold_world_mutations();
  ok = sc::call_script_function(queued) && ok;
  sc::release_world_mutations();
  sc::flush_deferred_mutations();
  rt::unbind_scripting_runtime(locator);
  return ok ? world.state_hash() : 0U;
}

template <typename T, bool (rt::World::*Get)(rt::Entity, T *) const noexcept>
void compare_row(const rt::World &a, const rt::World &b, rt::Entity entity,
                 const char *reflectedName, bool *same) {
  const TypeDescriptor *descriptor =
      engine::core::global_type_registry().find_type(reflectedName);
  T left{};
  T right{};
  const bool inLeft = (a.*Get)(entity, &left);
  if ((descriptor == nullptr) || (inLeft != (b.*Get)(entity, &right))) {
    *same = *same && (descriptor != nullptr);
    return;
  }
  const auto *l = reinterpret_cast<const unsigned char *>(&left);
  const auto *r = reinterpret_cast<const unsigned char *>(&right);
  for (std::size_t i = 0U; inLeft && (i < descriptor->fieldCount); ++i) {
    const TypeField &field = descriptor->fields[i];
    if (std::memcmp(l + field.offset, r + field.offset, field.size) != 0) {
      std::printf("FAIL: %s.%s differs between the parity Worlds\n",
                  reflectedName, field.name);
      *same = false;
    }
  }
}

/// Whether `entity` holds the same components, reflected field by field,
/// in both Worlds: what state_hash leaves out (lights, cameras) included.
bool same_components(const rt::World &a, const rt::World &b,
                     rt::Entity entity) {
  bool same = true;
#define ENGINE_COMPARE_ROW(Type, key, getter, adder, remover)                  \
  compare_row<rt::Type, &rt::World::getter>(a, b, entity,                      \
                                            "engine::runtime::" #Type, &same);
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_COMPARE_ROW)
#undef ENGINE_COMPARE_ROW
  return same;
}

/// Compares every planned field with what the flush left; counts them.
bool writes_landed(const rt::World &world,
                   const std::vector<WriteCheck> &checks, int *fields) {
  bool landed = true;
  for (const WriteCheck &check : checks) {
    std::vector<unsigned char> now(check.expected.size());
    if (!check.read(world, check.target, now.data())) {
      std::printf("FAIL: %s was gone after the flush\n", check.key.c_str());
      landed = false;
      continue;
    }
    for (const std::size_t i : check.fields) {
      const TypeField &field = check.descriptor->fields[i];
      if (std::memcmp(now.data() + field.offset,
                      check.expected.data() + field.offset, field.size) != 0) {
        std::printf("FAIL: %s.%s is not what the World made of the write\n",
                    check.key.c_str(), field.name);
        landed = false;
      }
    }
    *fields += check.keptAsWritten;
  }
  return landed;
}

/// "NAME = <the entity's Lua handle>".
std::string handle_line(const char *name, rt::Entity entity) {
  return std::string(name) + " = " + handle_value(entity) + "\n";
}

} // namespace

int main() {
  engine::tests::TestContext ctx;
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  if ((world == nullptr) || !engine::core::initialize_logging() ||
      !sc::initialize_scripting()) {
    return 1;
  }
  rt::ensure_runtime_reflection_registered();
  engine::core::ServiceLocator locator{};
  rt::bind_scripting_runtime(world.get(), locator);
  const rt::Entity entity = world->create_entity();
  const rt::Entity bare = world->create_scene_object();
  int types = 0;
  int fields = 0;
  std::uint32_t seed = 0U;
  std::string checks = "function check()\n";
#define ENGINE_CHECK_ROW(Type, key, getter, adder, remover)                    \
  add_and_check<rt::Type, &rt::World::adder, &rt::World::getter>(              \
      *world, entity, rt::key, "engine::runtime::" #Type, seed += 7U, &checks, \
      &types, &fields);
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_CHECK_ROW)
#undef ENGINE_CHECK_ROW
  checks += "end\n";
  std::printf("component views: %d types, %d fields checked\n", types,
              fields);
  ctx.check((types >= 10) && (fields >= 40),
            "the reflected types and fields were all generated into checks");
  std::string writes = "function write()\n";
  std::vector<WriteCheck> writeChecks;
#define ENGINE_PLAN_ROW(Type, key, getter, adder, remover)                     \
  plan_writes<rt::Type, &rt::World::adder, &rt::World::getter>(                \
      *world, copy_of(*world, entity), rt::key, "engine::runtime::" #Type,     \
      &writes, &writeChecks);
  ENGINE_PERSISTENT_COMPONENT_TABLE(ENGINE_PLAN_ROW)
#undef ENGINE_PLAN_ROW
  writes += "end\n";
  std::unique_ptr<rt::World> viaEngine(new (std::nothrow) rt::World());
  std::unique_ptr<rt::World> viaViews(new (std::nothrow) rt::World());
  if ((viaEngine == nullptr) || (viaViews == nullptr)) {
    return 1;
  }
  rt::Entity p{};
  rt::Entity q{};
  rt::Entity pViews{};
  rt::Entity qViews{};
  make_parity_entities(*viaEngine, &p, &q);
  make_parity_entities(*viaViews, &pViews, &qViews);
  const std::uint64_t untouched = viaViews->state_hash();
  ctx.check((p == pViews) && (q == qViews) &&
                (viaEngine->state_hash() == untouched),
            "the two parity Worlds start identical");
  const std::string text =
      handle_line("E", entity) + handle_line("B", bare) +
      handle_line("P", p) + handle_line("Q", q) + checks + writes +
      refusal_checks(rt::kJsonKeyLightComponent) +
      write_paths(rt::kJsonKeyRigidBody, rt::kJsonKeyLightComponent,
                  rt::kJsonKeyCameraComponent);
  ctx.check(write_script(text), "write the generated script");
  ctx.check(sc::load_script(kScriptPath), "the generated script loads");
  ctx.check(sc::call_script_function("check"),
            "every reflected field reads from Lua as C++ holds it");
  ctx.check(sc::call_script_function("rejects"),
            "missing, unknown, unreflected, mistyped, refused, too large "
            "and unnamed are errors");
  sc::hold_world_mutations();
  ctx.check(sc::call_script_function("queued"),
            "a view reads a write still queued");
  ctx.check(sc::call_script_function("write"),
            "a write to every planned field queues");
  sc::release_world_mutations();
  sc::flush_deferred_mutations();
  int written = 0;
  ctx.check(writes_landed(*world, writeChecks, &written),
            "every type written through a view holds what the World makes "
            "of the write");
  std::printf("component writes: %zu types, %d fields kept as written\n",
              writeChecks.size(), written);
  ctx.check((writeChecks.size() >= 10U) && (written >= 40),
            "the writable types and fields were all generated into writes");
  ctx.check(sc::call_script_function("immediate"),
            "a write applies now in the mutation phase");
  rt::Transform bareTransform{};
  ctx.check(world->get_transform(bare, &bareTransform) &&
                (bareTransform.scale.y == 3.0F),
            "the write applied now reached the World");
  rt::unbind_scripting_runtime(locator);
  const std::uint64_t engineHash =
      run_parity(locator, *viaEngine, "engine_now", "engine_queued");
  const std::uint64_t viewsHash =
      run_parity(locator, *viaViews, "views_now", "views_queued");
  ctx.check((engineHash != 0U) && (engineHash != untouched),
            "the engine.* edits ran and changed the World");
  ctx.check(viewsHash == engineHash,
            "views and engine.* setters leave the same state hash");
  ctx.check(same_components(*viaEngine, *viaViews, p) &&
                same_components(*viaEngine, *viaViews, q),
            "views and engine.* setters leave the same components");
  sc::shutdown_scripting();
  static_cast<void>(std::remove(kScriptPath));
  engine::core::shutdown_logging();
  return ctx.finish("lua_component_views");
}

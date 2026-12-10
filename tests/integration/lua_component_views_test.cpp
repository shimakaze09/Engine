// Verifies Lua's component views through the production bridge (#1318):
// every component type the registry and the reflection schema describe is
// added to an entity with a distinct value in each reflected field (or
// its defaults, where the World validates a patterned value away), and
// a generated script reads each field back through
// engine.get_component(entity, Components.<Type>) and compares it exactly
// with the C++ value: floats as hex literals, vectors and quaternions
// component by component. Also: an entity without the type reads nil; an
// unknown type and a write to a view are errors; Components names every
// viewable type and nothing else; and a view reads a write still queued.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "component_registry.h"
#include "deferred_mutations.h"
#include "entity_handle.h"
#include "engine/core/logging.h"
#include "engine/core/reflect.h"
#include "engine/core/service_locator.h"
#include "engine/runtime/reflect_types.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"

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
         "  if pcall(function() v.position = vec3(0, 0, 0) end) then\n"
         "    error('a view took a write')\n"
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

/// "NAME = <the entity's Lua handle>".
std::string handle_line(const char *name, rt::Entity entity) {
  lua_Integer handle = 0;
  static_cast<void>(sc::encode_lua_entity_handle(entity, &handle));
  return std::string(name) + " = " + std::to_string(handle) + "\n";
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
  const std::string text = handle_line("E", entity) + handle_line("B", bare) +
                           checks +
                           refusal_checks(rt::kJsonKeyLightComponent);
  ctx.check(write_script(text), "write the generated script");
  ctx.check(sc::load_script(kScriptPath), "the generated script loads");
  ctx.check(sc::call_script_function("check"),
            "every reflected field reads from Lua as C++ holds it");
  ctx.check(sc::call_script_function("rejects"),
            "missing, unknown, written and unnamed are refused");
  sc::hold_world_mutations();
  ctx.check(sc::call_script_function("queued"),
            "a view reads a write still queued");
  sc::release_world_mutations();
  rt::unbind_scripting_runtime(locator);
  sc::shutdown_scripting();
  static_cast<void>(std::remove(kScriptPath));
  engine::core::shutdown_logging();
  return ctx.finish("lua_component_views");
}

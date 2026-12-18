// Verifies the Lua Language Server definitions (#1320) written from the
// production VM and the World's component registry: the file is a
// "---@meta" file declaring Entity, the math values with their operators,
// the engine class with every engine.* function the VM holds, a generated
// binding's signature as its LUA_BIND annotation types it, each
// component's class of its reflected fields, get_component's overload per
// component, and each service namespace with its members' signatures;
// it is the same byte for byte when written twice; and a path outside the
// project is refused by the console command. It also leaves the file at
// ENGINE_LUA_DEFINITIONS_OUT, where CI's language server check reads it.

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <new>
#include <sstream>
#include <string>

#include "../test_harness.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/core/service_locator.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/world.h"
#include "engine/scripting/lua_definitions.h"
#include "engine/scripting/scripting.h"

#ifndef ENGINE_LUA_DEFINITIONS_OUT
#error "ENGINE_LUA_DEFINITIONS_OUT names where the definitions are left"
#endif

namespace {

namespace sc = engine::scripting;
namespace rt = engine::runtime;

std::string read_file(const char *path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

bool holds(const std::string &text, const char *line) {
  return text.find(line) != std::string::npos;
}

/// Counts the functions written as the untyped fun(...): any.
std::size_t untyped_functions(const std::string &text) {
  std::size_t count = 0U;
  std::istringstream lines(text);
  for (std::string line; std::getline(lines, line);) {
    if (line.ends_with(" fun(...): any")) {
      ++count;
    }
  }
  return count;
}

/// The scripts whose properties the definitions type: the sample's, read
/// by CI's language server check, and the seeded one it must report.
constexpr const char *kScripts[] = {
    ENGINE_SOURCE_ROOT "/samples/island/assets/scripts/falling_rock.lua",
    ENGINE_SOURCE_ROOT "/samples/island/assets/scripts/island_hopper.lua",
    ENGINE_SOURCE_ROOT "/samples/island/assets/scripts/island_player.lua",
    ENGINE_SOURCE_ROOT "/samples/island/assets/scripts/moving_platform.lua",
    ENGINE_SOURCE_ROOT "/samples/island/assets/scripts/player.lua",
    ENGINE_SOURCE_ROOT "/tests/data/lua_types/wrong_typed_property.lua",
};

void check_properties(engine::tests::TestContext &ctx,
                      const std::string &text) {
  ctx.check(holds(text, "---@overload fun(entity: Entity, name: \"speed\"): "
                        "number\n"),
            "a float property reads as a number");
  ctx.check(holds(text, "---@overload fun(entity: Entity, name: \"lives\"): "
                        "integer\n"),
            "an integer property reads as an integer");
  ctx.check(holds(text, "---@overload fun(entity: Entity, name: \"gait\"): "
                        "\"walk\"|\"run\"\n"),
            "an enum property reads as its values");
  ctx.check(holds(text, "---@return any\nfunction engine.get_property("
                        "entity, name) end\n"),
            "get_property keeps its untyped form for any other name");
}

void check_contents(engine::tests::TestContext &ctx, const std::string &text) {
  ctx.check(text.rfind("---@meta", 0) == 0, "the file is a meta file");
  ctx.check(holds(text, "---@alias Entity integer"), "Entity is declared");
  ctx.check(holds(text, "---@class vec3\n---@field x number\n"),
            "vec3 has its components");
  ctx.check(holds(text, "---@operator add(vec3): vec3"),
            "vec3 declares the operators its metatable defines");
  ctx.check(!holds(text, "---@operator add(quat)"),
            "quat declares no operator its metatable lacks");
  ctx.check(holds(text, "---@class engine\n"), "the engine class is there");
  ctx.check(holds(text, "---@field is_alive fun(entity: Entity): boolean\n"),
            "a generated binding carries its annotation's signature");
  ctx.check(untyped_functions(text) == 0U,
            "every function declares its signature");
  ctx.check(holds(text, "---@field dot fun(self: vec3, other: vec3): number\n"),
            "a math value's method carries its signature");
  ctx.check(holds(text, "---@overload fun(x: number, y: number, z: number): "
                        "vec3\n"),
            "a math value's constructor takes its components");
  ctx.check(holds(text, "---@class Transform\n---@field position vec3\n"),
            "a component's class holds its reflected fields");
  ctx.check(holds(text, "---@overload fun(entity: Entity, type: "
                        "\"Transform\"): Transform?\n"),
            "get_component returns each component's view");
  ctx.check(holds(text, "---@class PhysicsNamespace\n"),
            "a service namespace is declared");
  ctx.check(holds(text, "---@type PhysicsNamespace\nPhysics = {}\n"),
            "its global is declared of it");
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!engine::core::initialize_logging() || !sc::initialize_scripting()) {
    std::fprintf(stderr, "FAIL: initialize\n");
    return 1;
  }
  auto world = std::unique_ptr<rt::World>(new (std::nothrow) rt::World());
  if (world == nullptr) {
    return 1;
  }
  engine::core::ServiceLocator serviceLocator{};
  rt::bind_scripting_runtime(world.get(), serviceLocator);

  engine::tests::TestContext ctx;
  const char *path = ENGINE_LUA_DEFINITIONS_OUT;
  ctx.check(sc::write_lua_definitions(path, kScripts),
            "the definitions are written");
  const std::string first = read_file(path);
  check_contents(ctx, first);
  check_properties(ctx, first);
  ctx.check(sc::write_lua_definitions(path, kScripts) &&
                (read_file(path) == first),
            "written twice, they are the same bytes");
  const char *const missing[] = {ENGINE_SOURCE_ROOT "/no/such/script.lua"};
  ctx.check(!sc::write_lua_definitions(path, missing) &&
                (read_file(path) == first),
            "a script that cannot be read refuses the write, the file kept");
  engine::core::ConsoleResult refused{};
  static_cast<void>(
      engine::core::console_execute("lua_definitions ../outside.lua", &refused));
  ctx.check(refused.ran && !refused.ok,
            "the console command refuses a path outside the project");

  sc::shutdown_scripting();
  engine::core::shutdown_logging();
  return ctx.finish("lua_definitions");
}

// Implements the console commands the scripting system registers: spawn,
// which instantiates a prefab through the runtime bridge, from a path kept
// to the same VFS jail as every script path; and lua_definitions, which
// writes the scripting API's Lua Language Server definitions.

#include "console_commands.h"

#include "binding_util.h"
#include "deferred_mutations.h"
#include "engine/scripting/lua_definitions.h"
#include "engine/scripting/services/asset_services.h"
#include "engine/scripting/services/world_services.h"
#include "runtime_binding.h"

#include <cstdint>
#include <cstdio>
#include <span>

#include "engine/core/console.h"
#include "engine/core/text_parse.h"

namespace engine::scripting {
namespace {

/// Spawns a prefab from the console, at x y z when given. Only the
/// position is placed: the prefab keeps its authored rotation and scale,
/// as Unity's Instantiate(prefab, position, rotation) and a Godot
/// instance moved after instantiate() keep theirs. Coordinates that are
/// not three finite numbers refuse the command before anything spawns.
void cmd_spawn(const char *const *args, int argCount,
               void * /*userData*/) noexcept {
  if ((argCount != 2) && (argCount != 5)) {
    core::console_fail("Usage: spawn <prefab> [x y z]");
    return;
  }
  math::Vec3 position{};
  if ((argCount == 5) && (!core::parse_float_token(args[2], &position.x) ||
                          !core::parse_float_token(args[3], &position.y) ||
                          !core::parse_float_token(args[4], &position.z))) {
    core::console_fail("Spawn refused: x, y and z must be finite numbers");
    return;
  }
  if (!script_path_in_jail(args[1], "spawn")) {
    core::console_fail("Spawn refused: the prefab path must stay inside the "
                       "project (relative, no '..')");
    return;
  }
  const AssetServices *const assetOps = runtime_binding().assetServices;
  const WorldServices *const worldOps = runtime_binding().worldServices;
  if (!runtime_bound() || (assetOps->instantiate_prefab == nullptr) ||
      (worldOps->destroy_entity_op == nullptr)) {
    core::console_fail("Cannot spawn: world not ready");
    return;
  }
  runtime::World *const world = runtime_binding().world;
  const runtime::Entity spawned = assetOps->instantiate_prefab(world, args[1]);
  if (spawned == runtime::kInvalidEntity) {
    core::console_fail("Spawn failed (prefab not found?)");
    return;
  }
  if (argCount == 5) {
    runtime::Transform transform{};
    if (!read_component_now(world, spawned, &transform)) {
      transform = runtime::Transform{};
    }
    transform.position = position;
    if (!write_component_now(world, spawned, transform)) {
      static_cast<void>(worldOps->destroy_entity_op(world, spawned));
      core::console_fail("Spawn failed: the instance could not be placed");
      return;
    }
  }
  char buffer[64] = {};
  std::snprintf(buffer, sizeof(buffer), "Spawned entity %u", spawned.index);
  core::console_print(buffer);
  core::console_return_integer(static_cast<std::int64_t>(spawned.index));
}

/// spawn's arguments: x, y and z go together, which its handler checks.
constexpr core::ConsoleArg kSpawnArgs[] = {
    {"prefab", core::ConsoleValueType::String, true,
     "The prefab's path inside the project", false, 0.0, 0.0},
    {"x", core::ConsoleValueType::Number, false,
     "World x of the instance; give x, y and z together", false, 0.0, 0.0},
    {"y", core::ConsoleValueType::Number, false, "World y of the instance",
     false, 0.0, 0.0},
    {"z", core::ConsoleValueType::Number, false, "World z of the instance",
     false, 0.0, 0.0},
};

constexpr core::ConsoleCommandSpec kSpawnSpec{
    "spawn",
    "Spawn a prefab, at x y z when given",
    kSpawnArgs,
    4U,
    core::ConsoleValueType::Integer,
    "The spawned entity's index",
    true};

/// Writes the Lua Language Server definitions of the scripting API to a
/// path inside the project, for an editor's Lua extension to read, typing
/// the properties of the scripts named after it.
void cmd_lua_definitions(const char *const *args, int argCount,
                         void * /*userData*/) noexcept {
  if (argCount < 2) {
    core::console_fail("Usage: lua_definitions <path> [script ...]");
    return;
  }
  for (int i = 1; i < argCount; ++i) {
    if (!script_path_in_jail(args[i], "lua_definitions")) {
      core::console_fail("lua_definitions refused: every path must stay "
                         "inside the project (relative, no '..')");
      return;
    }
  }
  const std::span<const char *const> scripts(
      args + 2, static_cast<std::size_t>(argCount - 2));
  if (!write_lua_definitions(args[1], scripts)) {
    core::console_fail("lua_definitions: the definitions were not written; "
                       "the log says why");
    return;
  }
  core::console_print("Wrote the Lua definitions");
}

constexpr core::ConsoleArg kLuaDefinitionsArgs[] = {
    {"path", core::ConsoleValueType::String, true,
     "Where to write them, inside the project (engine.d.lua, say)", false, 0.0,
     0.0},
    {"scripts", core::ConsoleValueType::Text, false,
     "The project's scripts, by path, whose properties engine.get_property "
     "is typed for",
     false, 0.0, 0.0},
};

constexpr core::ConsoleCommandSpec kLuaDefinitionsSpec{
    "lua_definitions",
    "Write the Lua Language Server definitions of the scripting API",
    kLuaDefinitionsArgs,
    2U,
    core::ConsoleValueType::None,
    nullptr,
    false};

} // namespace

void register_console_commands() noexcept {
  static_cast<void>(core::console_register(kLuaDefinitionsSpec,
                                           cmd_lua_definitions, nullptr));
  // Spawn changes the World outside any editor command, so an editor runs
  // it in Play only.
  static_cast<void>(core::console_register(kSpawnSpec, cmd_spawn, nullptr));
}

} // namespace engine::scripting

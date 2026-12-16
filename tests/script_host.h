// Gives a test's World an entity running a Lua module, as an author
// attaches a script to an entity in a scene: the tests that drive a
// scripted run through EnginePipeline add theirs this way after
// initialize and before the first frame, which is where the run's first
// frame finds it and starts it.
#pragma once

#include <cstdio>

#include "engine/runtime/world.h"

namespace engine::tests {

/// The name the host entity carries, so a test can find it again.
inline constexpr const char *kScriptHostName = "Script Host";

/// Creates an entity named kScriptHostName in `world` whose first
/// behaviour runs the Lua module at `scriptPath`; the invalid entity when
/// the World refuses any part of it.
inline engine::runtime::Entity
attach_script_host(engine::runtime::World &world,
                   const char *scriptPath) noexcept {
  const engine::runtime::Entity host = world.create_scene_object();
  if (host == engine::runtime::kInvalidEntity) {
    return engine::runtime::kInvalidEntity;
  }
  engine::runtime::NameComponent name{};
  std::snprintf(name.name, sizeof(name.name), "%s", kScriptHostName);
  engine::runtime::ScriptComponent script{};
  std::snprintf(script.behaviours[0].scriptPath,
                sizeof(script.behaviours[0].scriptPath), "%s", scriptPath);
  if (!world.add_name_component(host, name) ||
      !world.add_script_component(host, script)) {
    static_cast<void>(world.destroy_entity(host));
    return engine::runtime::kInvalidEntity;
  }
  return host;
}

} // namespace engine::tests

// The function-pointer bridge through which the Lua animation bindings
// reach the runtime's animation system, which scripting does not link.

#pragma once

#include <cstddef>

#include "engine/core/entity.h"

namespace engine::scripting {

/// Function-pointer bridge the runtime installs so the animation Lua
/// bindings reach the animation system without an upward link dependency
/// (scripting never links engine_runtime).
struct AnimationScriptBridge final {
  bool (*queueParam)(core::Entity entity, const char *name,
                     float value) noexcept = nullptr;
  std::size_t (*firedEventCount)() noexcept = nullptr;
  bool (*firedEventAt)(std::size_t index, core::Entity *outEntity,
                       const char **outName) noexcept = nullptr;
};

/// Installs (or, with a default-constructed bridge, clears) the animation
/// bridge the Lua animation bindings call through.
void set_animation_script_bridge(const AnimationScriptBridge &bridge) noexcept;

} // namespace engine::scripting

// Declares Lua's component views: engine.get_component(entity, type)
// returns a view of one of the entity's components whose fields are the
// type's reflected fields, read and written by their C++ names, and the
// Components table names every type a view can show. Both come from the
// reflection schema and the runtime's component registry, so a component
// that joins them is reachable from Lua without binding code.

#pragma once

#include "engine/scripting/services/service_types.h"

extern "C" {
#include "lua.h"
}

namespace engine::scripting {

/// Pushes a view of `entity`'s component named by its scene key
/// ("RigidBody"), or nil when the entity has none of it or no component is
/// named so: how a component script property reads.
void push_component_view(lua_State *state, runtime::Entity entity,
                         const char *sceneKey) noexcept;

/// Adds get_component to the engine table at the top of the stack, and
/// installs the Components global and the view metatable.
void register_component_view_bindings(lua_State *state) noexcept;

} // namespace engine::scripting

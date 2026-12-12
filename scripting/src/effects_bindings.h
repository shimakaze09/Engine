// Declares the effects Lua bindings: the calls that play, stop and clear
// an entity's authored Particle Emitter and count its particles.

#pragma once

struct lua_State;

namespace engine::scripting {

/// Registers this module's engine-table bindings; expects the table at the
/// top of the Lua stack.
void register_effects_bindings(lua_State *state) noexcept;

} // namespace engine::scripting

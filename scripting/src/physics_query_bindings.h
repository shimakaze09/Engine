// Declares the physics scene-query Lua bindings (raycasts, overlaps,
// sweeps) and the layer-bits reader they share with the collision-layer
// bindings.

#pragma once

#include <cstdint>

struct lua_State;

namespace engine::scripting {

/// Registers engine.raycast, raycast_all, overlap_sphere, overlap_box and
/// the three sweeps; expects the engine table at the top of the Lua stack.
void register_physics_query_bindings(lua_State *state) noexcept;

/// Reads argument `index` as layer bits: a Lua integer whose low 32 bits
/// are the bits, so `~engine.layer_mask("Player")` (a negative integer in
/// Lua 5.4) means every layer but Player. Anything else is refused with a
/// Warning naming `what`, and `*out` is left unchanged.
bool read_layer_bits(lua_State *state, int index, const char *what,
                     std::uint32_t *out) noexcept;

} // namespace engine::scripting

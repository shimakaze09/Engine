// Declares the Lua bindings of render layers and shadows: a mesh's render
// layers, Cast Shadows and Receive Shadows, a camera's culling mask and a
// light's culling mask.

#pragma once

struct lua_State;

namespace engine::scripting {

/// Registers set_/get_render_layers, set_/get_cast_shadows,
/// set_/get_receive_shadows, set_/get_camera_culling_mask and
/// set_/get_light_culling_mask on the engine table at the top of the Lua
/// stack. Each setter answers false for an argument that is not a live
/// entity with the component, or not a value of the field's type (a mask
/// is an integer in [0, 2^32)), and writes through the same-frame queue
/// every component setter uses. Each getter answers nil where its setter
/// would refuse the entity. Main thread only.
void register_render_layer_bindings(lua_State *state) noexcept;

} // namespace engine::scripting

// Declares audio Lua bindings: sound loading and playback, music, bus and
// master volume, and play, stop and pause of authored AudioSources.

#pragma once

struct lua_State;

namespace engine::scripting {

/// Registers this module's engine-table bindings; expects the table at the
/// top of the Lua stack.
void register_audio_bindings(lua_State *state) noexcept;

} // namespace engine::scripting

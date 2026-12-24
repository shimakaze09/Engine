// The Lua entity pools' test hook: how many pool slots are taken, for the
// suites that check nothing outlives a scene.

#pragma once

#include <cstddef>

namespace engine::scripting {

/// Pool slots Lua's pool_create has taken; a scene transition drains it to
/// zero.
std::size_t active_entity_pool_count() noexcept;

} // namespace engine::scripting

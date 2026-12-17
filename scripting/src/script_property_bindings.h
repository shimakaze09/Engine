// Declares the Lua binding that reads a script property for an entity.

#pragma once

#include <cstddef>

#include "engine/scripting/services/service_types.h"

struct lua_State;

namespace engine::scripting {

/// Lua binding: engine.get_property(entity, name).
int lua_engine_get_property(lua_State *state) noexcept;

/// Checks, as the behaviour at `behaviour` of `entity` begins, every value
/// the scene stores for it against what the script at `scriptPath`
/// declares, and reports each one it refuses with its field named: a
/// value of another type, an enum value it no longer lists, or a name it
/// does not declare. A refused value is never read: the property reads its
/// default, as engine.get_property returns it. Reported once a run each.
void check_script_property_overrides(runtime::Entity entity,
                                     const char *scriptPath,
                                     std::size_t behaviour) noexcept;

/// Forgets which property problems were already reported, so a new run
/// reports them again.
void reset_script_property_reports() noexcept;

} // namespace engine::scripting

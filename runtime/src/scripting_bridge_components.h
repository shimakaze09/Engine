// Declares the scripting bridge's generic component access: every
// persistent component type, read, written and removed by registry row,
// from the component registry the serializers and the Inspector dispatch
// through, so a type that joins the registry is reachable from Lua
// without binding code.

#pragma once

#include "engine/scripting/services/world_services.h"

namespace engine::runtime {

/// Fills `services`' component_type_count, component_type_at,
/// read_component, write_component and remove_component.
void fill_component_services(scripting::WorldServices *services) noexcept;

} // namespace engine::runtime

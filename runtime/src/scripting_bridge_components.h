// Declares the component-view half of the scripting bridge: every
// persistent component type, generically, from the component registry
// the serializers and the Inspector dispatch through, so a type that joins
// the registry is reachable from Lua without binding code.

#pragma once

#include "engine/scripting/services/world_services.h"

namespace engine::runtime {

/// Fills `services`' component_type_count, component_type_at and
/// read_component.
void fill_component_view_services(scripting::WorldServices *services) noexcept;

} // namespace engine::runtime

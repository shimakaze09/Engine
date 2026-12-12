// Declares the navigation half of the scripting bridge: the
// NavigationServices table scripting's navigation bindings call, on the
// scene's navigation meshes and the run's navigation agents.

#pragma once

#include "engine/scripting/services/navigation_services.h"

namespace engine::runtime {

/// Every NavigationServices operation, bound by member name. Paths are
/// found on the SceneNavigation bound with bind_scene_navigation and agents
/// steered through the NavAgents bound with bind_nav_agents; each operation
/// fails while its target is unbound.
scripting::NavigationServices make_scripting_navigation_services() noexcept;

} // namespace engine::runtime

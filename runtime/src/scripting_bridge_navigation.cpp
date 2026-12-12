// Implements the navigation half of the scripting bridge
// (scripting_bridge_navigation.h): path queries on the bound scene
// navigation and commands to the bound navigation agents.

#include "scripting_bridge_navigation.h"

#include "engine/math/vec3.h"
#include "engine/runtime/nav_agent.h"
#include "engine/runtime/scene_navigation.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

namespace {

// Scripting cannot see navigation, so it spells the path results itself.
static_assert(
    (static_cast<int>(scripting::RuntimePathResult::Found) ==
     static_cast<int>(navigation::NavPathResult::Found)) &&
        (static_cast<int>(scripting::RuntimePathResult::OffMesh) ==
         static_cast<int>(navigation::NavPathResult::OffMesh)) &&
        (static_cast<int>(scripting::RuntimePathResult::Unreachable) ==
         static_cast<int>(navigation::NavPathResult::Unreachable)) &&
        (static_cast<int>(scripting::RuntimePathResult::TooLong) ==
         static_cast<int>(navigation::NavPathResult::TooLong)),
    "the scripting path results mirror the navigation ones");

scripting::RuntimePathResult
scripting_find_path_op(World *, scripting::RuntimePathPoint start,
                       scripting::RuntimePathPoint end,
                       scripting::RuntimePathPoint *out, std::size_t capacity,
                       std::size_t *outCount) noexcept {
  // The corners a script can be handed at once; the binding's own buffer
  // is this size.
  constexpr std::size_t kMaxCorners = 256U;
  SceneNavigation *navigation = bound_scene_navigation();
  if ((navigation == nullptr) || (out == nullptr) || (outCount == nullptr)) {
    return scripting::RuntimePathResult::OffMesh;
  }
  math::Vec3 corners[kMaxCorners];
  std::size_t count = 0U;
  const navigation::NavPathResult result = navigation->find_path(
      math::Vec3(start.x, start.y, start.z), math::Vec3(end.x, end.y, end.z),
      corners,
      (capacity < kMaxCorners) ? capacity : kMaxCorners, &count);
  *outCount = 0U;
  if (result == navigation::NavPathResult::Found) {
    for (std::size_t i = 0U; i < count; ++i) {
      out[i] =
          scripting::RuntimePathPoint{corners[i].x, corners[i].y, corners[i].z};
    }
    *outCount = count;
  }
  return static_cast<scripting::RuntimePathResult>(result);
}

// Scripting cannot see the runtime's agent types, so it spells them
// itself.
static_assert(
    (static_cast<int>(scripting::RuntimeNavAgentStatus::Idle) ==
     static_cast<int>(NavAgentStatus::Idle)) &&
        (static_cast<int>(scripting::RuntimeNavAgentStatus::Pending) ==
         static_cast<int>(NavAgentStatus::Pending)) &&
        (static_cast<int>(scripting::RuntimeNavAgentStatus::Moving) ==
         static_cast<int>(NavAgentStatus::Moving)) &&
        (static_cast<int>(scripting::RuntimeNavAgentStatus::Arrived) ==
         static_cast<int>(NavAgentStatus::Arrived)) &&
        (static_cast<int>(scripting::RuntimeNavAgentStatus::Failed) ==
         static_cast<int>(NavAgentStatus::Failed)),
    "the scripting agent statuses mirror the runtime ones");
static_assert(
    (static_cast<int>(scripting::RuntimeNavAgentFailure::None) ==
     static_cast<int>(NavAgentFailure::None)) &&
        (static_cast<int>(scripting::RuntimeNavAgentFailure::OffMesh) ==
         static_cast<int>(NavAgentFailure::OffMesh)) &&
        (static_cast<int>(scripting::RuntimeNavAgentFailure::Unreachable) ==
         static_cast<int>(NavAgentFailure::Unreachable)) &&
        (static_cast<int>(scripting::RuntimeNavAgentFailure::TooLong) ==
         static_cast<int>(NavAgentFailure::TooLong)) &&
        (static_cast<int>(scripting::RuntimeNavAgentFailure::CannotMove) ==
         static_cast<int>(NavAgentFailure::CannotMove)),
    "the scripting agent failures mirror the runtime ones");

bool scripting_set_nav_destination_op(World *world,
                                      Entity entity, float x, float y,
                                      float z) noexcept {
  NavAgents *agents = bound_nav_agents();
  return (world != nullptr) && (agents != nullptr) &&
         agents->set_destination(*world, entity, math::Vec3(x, y, z));
}

bool scripting_stop_nav_agent_op(World *world,
                                 Entity entity) noexcept {
  NavAgents *agents = bound_nav_agents();
  return (world != nullptr) && (agents != nullptr) &&
         agents->stop(*world, entity);
}

bool scripting_nav_agent_state_op(
    World *world, Entity entity,
    scripting::RuntimeNavAgentState *out) noexcept {
  NavAgents *agents = bound_nav_agents();
  NavAgentInfo info{};
  if ((world == nullptr) || (agents == nullptr) || (out == nullptr) ||
      !agents->info(*world, entity, &info)) {
    return false;
  }
  out->status = static_cast<scripting::RuntimeNavAgentStatus>(info.status);
  out->failure = static_cast<scripting::RuntimeNavAgentFailure>(info.failure);
  out->remainingDistance = info.remainingDistance;
  out->speed = info.speed;
  return true;
}

} // namespace

scripting::NavigationServices make_scripting_navigation_services() noexcept {
  scripting::NavigationServices s{};
  s.find_path_op = &scripting_find_path_op;
  s.set_nav_destination_op = &scripting_set_nav_destination_op;
  s.stop_nav_agent_op = &scripting_stop_nav_agent_op;
  s.nav_agent_state_op = &scripting_nav_agent_state_op;
  return s;
}

} // namespace engine::runtime
